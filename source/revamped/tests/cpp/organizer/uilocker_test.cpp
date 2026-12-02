// MO2 Revamped: tests for the lock while a program runs (uilocker.cpp) (not shipped): the
// window of a launch without MO2 on screen, the card over the main window or the dialog in
// front (and how it follows it), the message and buttons of each reason, the programs'
// names, what is disabled and enabled again, Unlock, Exit Now and Cancel. uilocker.cpp is
// part of this source; the main window's header isn't needed. Offscreen: nothing reaches
// the user's screen. Build and run: coverage.ps1 -Only organizer -OnlyTests uilocker_test
#include "testkit.h"

#include <utility.h>

#include <QApplication>
#include <QDialog>
#include <QDockWidget>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QLabel>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QStatusBar>
#include <QTest>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include <memory>
#include <thread>

#define MAINWINDOW_H
#include "uilocker.cpp"

namespace
{
void pump()
{
  for (int i = 0; i < 3; ++i) {
    QApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
}

// the lock looks for the window to cover five times a second
void tick()
{
  QTest::qWait(450);
  pump();
}

// the lock's window: a dialog of its own, or the layer over a window
QWidget* lockDialog()
{
  for (auto* w : QApplication::topLevelWidgets()) {
    if (w->objectName() == "UILockerDialog") {
      return w;
    }
  }
  return nullptr;
}

QList<QWidget*> overlaysIn(QWidget* host)
{
  return host->findChildren<QWidget*>("uiLockerOverlay", Qt::FindDirectChildrenOnly);
}

QWidget* overlayIn(QWidget* host)
{
  return overlaysIn(host).value(0);
}

QString textOf(QWidget* lock, const char* label)
{
  if (lock == nullptr) {
    return "(no lock)";
  }
  auto* l = lock->findChild<QLabel*>(label);
  return l ? l->text() : "(no label)";
}

QString message(QWidget* lock)
{
  return textOf(lock, "uiLockerMessage");
}

QString info(QWidget* lock)
{
  return textOf(lock, "uiLockerInfo");
}

QStringList buttons(QWidget* lock)
{
  QStringList texts;
  if (lock) {
    for (auto* b : lock->findChildren<QPushButton*>()) {
      texts << b->text();
    }
  }
  return texts;
}

void click(QWidget* lock, const QString& text)
{
  if (lock) {
    for (auto* b : lock->findChildren<QPushButton*>()) {
      if (b->text() == text) {
        b->click();
        return;
      }
    }
  }
  CHECK(!"the lock has no such button");
}

// MO2's main window as far as the lock knows it
struct Main
{
  QMainWindow window;
  QWidget* central = new QWidget;
  QToolBar* tools  = new QToolBar;
  QDockWidget* log = new QDockWidget;
  // disabled before the lock: it stays that way
  QToolBar* off = new QToolBar;

  Main()
  {
    window.setCentralWidget(central);
    window.menuBar()->addMenu("File");
    window.statusBar()->showMessage("ready");
    window.addToolBar(tools);
    window.addToolBar(off);
    window.addDockWidget(Qt::BottomDockWidgetArea, log);
    off->setEnabled(false);
    window.resize(900, 600);
    window.show();
    pump();
  }

  bool allEnabled() const
  {
    return central->isEnabled() && window.menuBar()->isEnabled() &&
           window.statusBar()->isEnabled() && tools->isEnabled() && log->isEnabled();
  }
  bool allDisabled() const
  {
    return !central->isEnabled() && !window.menuBar()->isEnabled() &&
           !window.statusBar()->isEnabled() && !tools->isEnabled() && !log->isEnabled();
  }
};

// a shortcut starts a program without MO2 on screen: a window of the lock's own
void testWithoutWindow()
{
  UILocker locker;
  CHECK(&UILocker::instance() == &locker);
  locker.setUserInterface(nullptr);
  CHECK(!locker.locked());
  CHECK(locker.result() == UILocker::NoResult);

  // another dialog open at the time: its content is disabled, a dialog in it isn't
  QDialog other;
  auto* field = new QPushButton("field", &other);
  auto* inner = new QDialog(&other);
  other.resize(100, 100);

  auto first = locker.lock(UILocker::LockUI);
  pump();
  QPointer<QWidget> lock = lockDialog();
  CHECK(lock != nullptr);
  if (!lock) {
    return;
  }
  CHECK(locker.locked());
  CHECK(locker.result() == UILocker::StillLocked);
  CHECK(first->result() == UILocker::StillLocked);
  CHECK(lock->isVisible() && lock->isEnabled() && lock->isWindow());
  CHECK(message(lock) == "Mod Organizer is currently running an application.");
  CHECK(buttons(lock) == QStringList{"Unlock"});
  // no card with a shadow: there is nothing under it
  CHECK(lock->findChild<QFrame*>("uiLockerCard")->graphicsEffect() == nullptr);
  CHECK(!field->isEnabled());
  CHECK(inner->isEnabled());

  // nothing changed: the same window stays
  tick();
  CHECK(lockDialog() == lock);

  first->setInfo(12, "game.exe");
  CHECK(first->pid() == 12);
  CHECK(first->name() == "game.exe");
  CHECK(info(lock) == "game.exe (12)");

  // the newest first, two at most
  auto second = locker.lock(UILocker::LockUI);
  second->setInfo(13, "tool.exe");
  CHECK(info(lock) == "tool.exe (13), game.exe (12)");
  auto third = locker.lock(UILocker::LockUI);
  third->setInfo(14, "editor.exe");
  CHECK(info(lock) == "editor.exe (14), tool.exe (13)...");

  // a program that ends takes its name away
  second.reset();
  CHECK(locker.locked());
  CHECK(info(lock) == "editor.exe (14), game.exe (12)");

  // Unlock lets go of the newest first
  click(lock, "Unlock");
  pump();
  CHECK(locker.result() == UILocker::ForceUnlocked);
  CHECK(locker.locked());
  CHECK(info(lock) == "game.exe (12)");
  click(lock, "Unlock");
  pump();
  CHECK(!locker.locked());
  CHECK(lock == nullptr);
  CHECK(field->isEnabled());

  // a question that opens during such a launch takes the card, and the window comes back
  {
    auto session = locker.lock(UILocker::LockUI);
    pump();
    QDialog question;
    question.setModal(true);
    question.resize(400, 300);
    question.show();
    question.activateWindow();
    tick();
    CHECK(overlayIn(&question) != nullptr);
    CHECK(lockDialog() == nullptr);
    question.close();
    tick();
    CHECK(lockDialog() != nullptr && lockDialog()->isVisible());
    CHECK(overlayIn(&question) == nullptr);
    CHECK(message(lockDialog()) == "Mod Organizer is currently running an application.");
  }
  pump();
  CHECK(lockDialog() == nullptr);

  // a name that arrives after the lock is gone
  first->setInfo(15, "late.exe");
  CHECK(lockDialog() == nullptr);
  first.reset();
  third.reset();
  CHECK(!locker.locked());
}

void testOverWindow()
{
  Main main;
  UILocker locker;
  locker.setUserInterface(&main.window);

  auto session = locker.lock(UILocker::LockUI);
  session->setInfo(7, "game.exe");
  pump();
  QPointer<QWidget> lock = overlayIn(&main.window);
  CHECK(lock != nullptr);
  if (!lock) {
    return;
  }
  CHECK(lockDialog() == nullptr);
  CHECK(!lock->isWindow() && lock->isVisible() && lock->isEnabled());
  CHECK(lock->geometry() == main.window.rect());
  CHECK(message(lock) == "Mod Organizer is locked while the application is running.");
  CHECK(info(lock) == "game.exe (7)");
  auto* card = lock->findChild<QFrame*>("uiLockerCard");
  CHECK(card != nullptr &&
        qobject_cast<QGraphicsDropShadowEffect*>(card->graphicsEffect()) != nullptr);
  CHECK(main.allDisabled() && !main.off->isEnabled());

  // the card follows the window's size
  main.window.resize(1100, 700);
  pump();
  CHECK(lock->geometry() == main.window.rect());

  // the same window: the layer isn't made again
  tick();
  CHECK(overlayIn(&main.window) == lock);

  // the other reasons change the message and the buttons
  auto output = locker.lock(UILocker::OutputRequired);
  pump();
  CHECK(message(lock) ==
        "The application must run to completion because its output is required.");
  CHECK(buttons(lock) == QStringList{"Unlock"});
  output.reset();

  auto exit = locker.lock(UILocker::PreventExit);
  pump();
  CHECK(message(lock) ==
        "Mod Organizer is waiting on an application to close before exiting.");
  CHECK((buttons(lock) == QStringList{"Exit Now", "Cancel"}));
  click(lock, "Cancel");
  pump();
  CHECK(locker.result() == UILocker::Cancelled);
  CHECK(exit->result() == UILocker::Cancelled);
  CHECK(locker.locked());
  auto again = locker.lock(UILocker::PreventExit);
  CHECK(locker.result() == UILocker::StillLocked);
  click(lock, "Exit Now");
  pump();
  CHECK(locker.result() == UILocker::ForceUnlocked);

  // a control that goes away while locked isn't enabled again
  delete main.log;
  main.log = nullptr;

  session.reset();
  pump();
  CHECK(!locker.locked());
  CHECK(lock == nullptr);
  CHECK(main.central->isEnabled() && main.window.menuBar()->isEnabled() &&
        main.window.statusBar()->isEnabled() && main.tools->isEnabled());
  CHECK(!main.off->isEnabled());

  // the window's later size changes find no layer to move
  main.window.resize(800, 500);
  pump();
}

// the card goes over the dialog in front, and back
void testFollowsDialogs()
{
  Main main;
  UILocker locker;
  locker.setUserInterface(&main.window);
  auto session = locker.lock(UILocker::LockUI);
  session->setInfo(7, "game.exe");
  pump();
  CHECK(overlayIn(&main.window) != nullptr);

  // a message box, a low dialog and a hidden one don't take it
  QMessageBox box(&main.window);
  box.setMinimumHeight(300);
  box.show();
  QDialog low(&main.window);
  low.resize(300, 100);
  low.show();
  QDialog hidden(&main.window);
  hidden.resize(300, 300);
  tick();
  CHECK(overlayIn(&main.window) != nullptr);
  CHECK(overlayIn(&box) == nullptr && overlayIn(&low) == nullptr &&
        overlayIn(&hidden) == nullptr);
  box.close();
  low.close();

  // a window of MO2's, not modal
  {
    QDialog tool(&main.window);
    auto* content = new QPushButton("content", &tool);
    auto* child   = new QDialog(&tool);
    tool.resize(400, 300);
    tool.show();
    tick();
    QPointer<QWidget> lock = overlayIn(&tool);
    CHECK(lock != nullptr);
    CHECK(overlayIn(&main.window) == nullptr);
    CHECK(info(lock) == "game.exe (7)");
    CHECK(message(lock) == "Mod Organizer is locked while the application is running.");
    CHECK(lock && lock->geometry() == tool.rect());
    tool.resize(500, 350);
    pump();
    CHECK(lock && lock->geometry() == tool.rect());

    // locking again disables what the dialog holds, not the card or its dialogs
    auto more = locker.lock(UILocker::LockUI);
    pump();
    CHECK(!content->isEnabled());
    CHECK(child->isEnabled());
    CHECK(overlayIn(&tool) && overlayIn(&tool)->isEnabled());
    more.reset();

    tool.close();
    tick();
    CHECK(overlayIn(&main.window) != nullptr);
    CHECK(overlayIn(&tool) == nullptr);
  }

  // a modal dialog: also one opened from it that is too low to hold the card
  {
    QDialog modal(&main.window);
    modal.setModal(true);
    modal.resize(400, 300);
    modal.show();
    modal.activateWindow();
    pump();
    CHECK(QApplication::activeModalWidget() == &modal);
    tick();
    CHECK(overlayIn(&modal) != nullptr);

    QDialog question(&modal);
    question.setModal(true);
    question.setFixedSize(300, 120);
    question.show();
    question.activateWindow();
    tick();
    CHECK(overlayIn(&modal) != nullptr && overlayIn(&question) == nullptr);
    question.close();
    modal.close();
    tick();
    CHECK(overlayIn(&main.window) != nullptr);
  }

  session.reset();
  pump();
  CHECK(main.allEnabled());
}

// the dialog under the card is destroyed: the next name or lock, which can come before the
// next look for a window, puts a card up again
void testCoveredDialogDestroyed()
{
  Main main;
  UILocker locker;
  locker.setUserInterface(&main.window);

  auto tool = std::make_unique<QDialog>(&main.window);
  tool->resize(400, 300);
  tool->show();
  pump();
  auto session = locker.lock(UILocker::LockUI);
  session->setInfo(7, "game.exe");
  CHECK(overlayIn(tool.get()) != nullptr);

  tool.reset();
  session->setInfo(8, "other.exe");
  CHECK(overlayIn(&main.window) != nullptr);
  CHECK(info(overlayIn(&main.window)) == "other.exe (8)");
  CHECK(message(overlayIn(&main.window)) ==
        "Mod Organizer is locked while the application is running.");
  CHECK(buttons(overlayIn(&main.window)) == QStringList{"Unlock"});
  pump();
  session.reset();
  pump();

  tool = std::make_unique<QDialog>(&main.window);
  tool->resize(400, 300);
  tool->show();
  pump();
  auto first = locker.lock(UILocker::LockUI);
  CHECK(overlayIn(tool.get()) != nullptr);
  tool.reset();
  auto second = locker.lock(UILocker::PreventExit);
  second->setInfo(9, "third.exe");
  CHECK(overlaysIn(&main.window).size() == 1);
  CHECK((buttons(overlayIn(&main.window)) == QStringList{"Exit Now", "Cancel"}));
  CHECK(info(overlayIn(&main.window)).startsWith("third.exe (9)"));
  second.reset();
  first.reset();
  pump();
  CHECK(!locker.locked());
  CHECK(main.allEnabled());
}

// a launch without MO2 on screen (run -e) is waiting and a second run comes in: its window
// preparing the mods is a modal child of the lock's own window (the active one). The lock
// looking again must not take it for a window to cover and delete its own window, and the
// child with it: that child lives on the stack of the second run (crash 2026-12-03, c0000374)
void testWindowInsideLockDialog()
{
  UILocker locker;
  locker.setUserInterface(nullptr);
  auto session = locker.lock(UILocker::LockUI);
  pump();
  QPointer<QWidget> lock = lockDialog();
  CHECK(lock != nullptr);
  if (!lock) {
    return;
  }

  // low (the lock's window itself would be the target) and high enough for a card
  for (const int height : {100, 300}) {
    QPointer<QDialog> progress = new QDialog(lock);
    progress->setWindowModality(Qt::ApplicationModal);
    progress->setFixedSize(420, height);
    progress->show();
    pump();
    CHECK(QApplication::activeModalWidget() == progress.data());
    tick();
    tick();
    CHECK(progress != nullptr);
    CHECK(lockDialog() == lock);
    CHECK(lock != nullptr && overlaysIn(lock).isEmpty());
    delete progress.data();
    tick();
    CHECK(lockDialog() == lock);
  }

  // a message box in it, skipped itself, leads to its parent: the lock's window
  {
    QPointer<QMessageBox> box = new QMessageBox(lock);
    box->setWindowModality(Qt::ApplicationModal);
    box->show();
    tick();
    CHECK(box != nullptr);
    CHECK(lockDialog() == lock);
    delete box.data();
  }

  // the lock goes (or moves over another modal window) with such a window still open:
  // the window stays, on screen
  QPointer<QDialog> still = new QDialog(lock);
  still->resize(420, 100);
  still->show();
  pump();
  {
    QDialog other;
    other.setModal(true);
    other.resize(400, 300);
    other.show();
    other.activateWindow();
    tick();
    CHECK(overlayIn(&other) != nullptr);
    CHECK(lock == nullptr);
    CHECK(still != nullptr && still->isVisible());
  }
  tick();
  QPointer<QWidget> again = lockDialog();
  CHECK(again != nullptr);
  if (again) {
    still->setParent(again, still->windowFlags());
    still->show();
  }
  session.reset();
  pump();
  CHECK(lockDialog() == nullptr);
  CHECK(still != nullptr && still->isVisible());
  delete still.data();
}

// a session let go of on another thread leaves on the interface's thread
void testOtherThread()
{
  Main main;
  UILocker locker;
  locker.setUserInterface(&main.window);

  auto session = locker.lock(UILocker::LockUI);
  std::thread worker([&] {
    session->setInfo(21, "worker.exe");
  });
  worker.join();
  pump();
  CHECK(info(overlayIn(&main.window)) == "worker.exe (21)");

  std::thread end([&] {
    session.reset();
  });
  end.join();
  // not processed yet: Unlock finds the session gone, then none at all
  QPointer<QWidget> lock = overlayIn(&main.window);
  CHECK(locker.locked());
  click(lock, "Unlock");
  CHECK(!locker.locked());
  click(lock, "Unlock");
  pump();
  CHECK(lock == nullptr);
  CHECK(main.allEnabled());
}

// MO2 closes with a program still running
void testDestroyedWhileLocked()
{
  Main main;
  std::shared_ptr<UILocker::Session> session;
  {
    UILocker locker;
    locker.setUserInterface(&main.window);
    session = locker.lock(UILocker::LockUI);
    pump();
    CHECK(main.allDisabled());
  }
  pump();
  CHECK(overlayIn(&main.window) == nullptr);
  CHECK(main.allEnabled());

  UILocker next;
  session.reset();
  CHECK(!next.locked());
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);

  testWithoutWindow();
  testOverWindow();
  testFollowsDialogs();
  testCoveredDialogDestroyed();
  testWindowInsideLockDialog();
  testOtherThread();
  testDestroyedWhileLocked();

  return kit::finish("uilocker_test");
}
