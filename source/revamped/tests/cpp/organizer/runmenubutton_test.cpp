// MO2 Revamped: tests for runmenutoolbutton.h (not shipped), the Run button: one side runs the
// program, the arrow's side opens the list of programs under it, and the click that closes
// that list neither runs anything nor opens it again. The mouse is synthetic events on Qt's
// offscreen platform; the user's cursor is never moved.
// Build and run: coverage.ps1 -Only organizer -OnlyTests runmenubutton_test
#include "runmenutoolbutton.h"

#include "testkit.h"

#include <QAction>
#include <QApplication>
#include <QMouseEvent>
#include <QStyle>
#include <QTest>
#include <QWidget>

#include <functional>

namespace
{
// sees the events that reach a widget after the application's filters
struct Seen : QObject
{
  int presses = 0, releases = 0, moves = 0;

  bool eventFilter(QObject*, QEvent* e) override
  {
    presses += e->type() == QEvent::MouseButtonPress ||
                       e->type() == QEvent::MouseButtonDblClick
                   ? 1
                   : 0;
    releases += e->type() == QEvent::MouseButtonRelease ? 1 : 0;
    moves += e->type() == QEvent::MouseMove ? 1 : 0;
    return false;
  }
};

bool send(QWidget* to, QEvent::Type type, const QPoint& global,
          Qt::MouseButton button = Qt::LeftButton)
{
  QMouseEvent e(type, to->mapFromGlobal(global), global,
                type == QEvent::MouseMove ? Qt::NoButton : button,
                type == QEvent::MouseButtonRelease ? Qt::NoButton : button,
                Qt::NoModifier);
  e.ignore();
  QApplication::sendEvent(to, &e);
  return e.isAccepted();
}

struct Rig
{
  QWidget window;
  RunMenuToolButton* button = new RunMenuToolButton(&window);
  QMenu menu;
  QAction run{"Run"};
  // a widget that only watches: events sent to it pass the application's filters first
  QWidget bystander;
  Seen seen;
  int runs = 0, opened = 0, closed = 0;

  Rig()
  {
    menu.addAction("Skyrim");
    menu.addAction("LOOT");
    button->setDefaultAction(&run);
    button->setMenu(&menu);
    button->setPopupMode(QToolButton::MenuButtonPopup);
    button->setGeometry(300, 10, 160, 40);
    window.setGeometry(100, 100, 480, 80);
    window.show();
    bystander.installEventFilter(&seen);
    QObject::connect(&run, &QAction::triggered, [this] {
      ++runs;
    });
    QObject::connect(&menu, &QMenu::aboutToShow, [this] {
      ++opened;
    });
    QObject::connect(&menu, &QMenu::aboutToHide, [this] {
      ++closed;
    });
    QCoreApplication::processEvents();
  }

  bool active() const { return button->property("menuButtonActive").toBool(); }
  // on the arrow's side, and on the program's
  QPoint arrow() const { return button->mapToGlobal(QPoint(150, 20)); }
  QPoint main() const { return button->mapToGlobal(QPoint(40, 20)); }
  bool press(const QPoint& at, Qt::MouseButton b = Qt::LeftButton)
  {
    return send(button, QEvent::MouseButtonPress, at, b);
  }
  bool release(const QPoint& at, Qt::MouseButton b = Qt::LeftButton)
  {
    return send(button, QEvent::MouseButtonRelease, at, b);
  }
  // a click on the arrow; `whileOpen` runs in the open list's loop and must close it
  void openList(const std::function<void()>& whileOpen)
  {
    bool ran = false;
    QTimer::singleShot(60, &window, [&] {
      ran = true;
      whileOpen();
    });
    // never left open
    QTimer::singleShot(4000, &menu, [this] {
      if (menu.isVisible()) {
        CHECK(false);
        menu.hide();
      }
    });
    press(arrow());
    release(arrow());
    CHECK(ran);
  }
};

void sides()
{
  Rig r;
  CHECK(RunMenuToolButton::menuButtonWidth() == 34);
  // the program's side runs it
  r.press(r.main());
  CHECK(!r.active());
  r.release(r.main());
  CHECK(r.runs == 1 && r.opened == 0);

  // the arrow's side starts at its width from the right edge
  CHECK(r.press(r.button->mapToGlobal(QPoint(160 - 34, 20))));
  CHECK(r.active());
  // let go elsewhere: nothing happens
  CHECK(r.release(r.main()));
  CHECK(!r.active() && r.opened == 0 && r.runs == 1);
  // one pixel further left is the program's side
  r.press(r.button->mapToGlobal(QPoint(160 - 35, 20)));
  CHECK(!r.active());
  r.release(r.button->mapToGlobal(QPoint(160 - 35, 20)));
  CHECK(r.runs == 2);

  // another button let go over the arrow doesn't open it
  r.press(r.arrow());
  r.release(r.arrow(), Qt::RightButton);
  CHECK(!r.active() && r.opened == 0);
  // another button pressed there is the tool button's own
  r.press(r.arrow(), Qt::RightButton);
  CHECK(!r.active());
  r.release(r.arrow(), Qt::RightButton);

  // without the menu's own side, or without a menu, the whole button runs
  r.button->setPopupMode(QToolButton::DelayedPopup);
  r.press(r.arrow());
  CHECK(!r.active());
  r.release(r.arrow());
  CHECK(r.runs == 3);
  r.button->setPopupMode(QToolButton::MenuButtonPopup);
  r.button->setMenu(nullptr);
  r.press(r.arrow());
  CHECK(!r.active());
  r.release(r.arrow());
  const int runs = r.runs;
  r.press(r.main());
  r.release(r.main());
  CHECK(r.runs == runs + 1);

  // a narrow button is all arrow
  r.button->setMenu(&r.menu);
  r.button->resize(20, 40);
  r.press(r.button->mapToGlobal(QPoint(1, 20)));
  CHECK(r.active());
  r.release(r.button->mapToGlobal(QPoint(30, 20)));
  CHECK(!r.active() && r.runs == runs + 1);

  // the menu taken away between the press and the release: nothing opens
  r.button->resize(160, 40);
  r.press(r.arrow());
  r.button->setMenu(nullptr);
  r.release(r.arrow());
  CHECK(r.opened == 0 && r.runs == runs + 1);
}

void opening()
{
  Rig r;
  r.openList([&] {
    CHECK(r.menu.isVisible() && r.active());
    CHECK(r.menu.testAttribute(Qt::WA_NoMouseReplay));
    // under the button, their right edges together
    const QPoint corner = r.button->mapToGlobal(QPoint(r.button->width(),
                                                       r.button->height()));
    CHECK(r.menu.pos() == QPoint(corner.x() - r.menu.width(), corner.y()));
    r.menu.hide();
    CHECK(!r.active());
  });
  CHECK(r.opened == 1 && r.closed == 1 && !r.active() && r.runs == 0);
  // closed by something else, no filter is left on the application
  CHECK(!send(&r.bystander, QEvent::MouseButtonPress, r.arrow()));
  CHECK(r.seen.presses == 1);

  // a list that is wider once it is shown is moved to stay on the arrow
  QMetaObject::Connection widen =
      QObject::connect(&r.menu, &QMenu::aboutToShow, [&] {
        r.menu.setMinimumWidth(r.menu.sizeHint().width() + 90);
      });
  r.openList([&] {
    const QPoint corner = r.button->mapToGlobal(QPoint(r.button->width(),
                                                       r.button->height()));
    CHECK(r.menu.x() + r.menu.width() == corner.x());
    r.menu.hide();
  });
  QObject::disconnect(widen);

  // a list already open (opened by the keyboard, say) is closed by the arrow
  r.menu.popup(QPoint(10, 10));
  const int opened = r.opened;
  r.press(r.arrow());
  CHECK(r.active());
  // let go elsewhere while it is open: the arrow stays pressed in
  r.release(r.main());
  CHECK(r.active() && r.menu.isVisible());
  r.press(r.arrow());
  r.release(r.arrow());
  CHECK(!r.menu.isVisible() && !r.active() && r.opened == opened);

  // another list takes the first one's place
  QMenu other;
  other.addAction("Other");
  r.button->setMenu(&other);
  r.openList([&] {
    // the old list says nothing about the button any more
    r.menu.popup(QPoint(10, 10));
    r.menu.hide();
    CHECK(r.active() && other.isVisible());
    other.hide();
    CHECK(!r.active());
  });
}

void dismissing()
{
  for (const QEvent::Type how :
       {QEvent::MouseButtonPress, QEvent::MouseButtonDblClick}) {
    Rig r;
    r.openList([&] {
      // anything that isn't the left button on the arrow goes where it was going
      send(&r.bystander, QEvent::MouseMove, r.arrow());
      send(&r.bystander, how, r.arrow(), Qt::RightButton);
      send(&r.bystander, how, r.main());
      CHECK(r.seen.moves == 1 && r.seen.presses == 2 && r.menu.isVisible());

      // the click on the arrow closes the list and goes no further
      CHECK(send(&r.bystander, how, r.arrow()));
      CHECK(r.seen.presses == 2 && !r.menu.isVisible() && !r.active());
    });
    CHECK(r.opened == 1);
    // the list's loop is over; the release of that click is still to come
    send(&r.bystander, QEvent::MouseMove, r.arrow());
    send(&r.bystander, QEvent::MouseButtonRelease, r.arrow(), Qt::RightButton);
    CHECK(r.seen.moves == 2 && r.seen.releases == 1);
    CHECK(send(&r.bystander, QEvent::MouseButtonRelease, r.arrow()));
    CHECK(r.seen.releases == 1);
    // then the application's events are left alone again
    send(&r.bystander, QEvent::MouseButtonRelease, r.arrow());
    send(&r.bystander, QEvent::MouseButtonPress, r.arrow());
    CHECK(r.seen.releases == 2 && r.seen.presses == 3);
    // the second's wait after it finds nothing to undo
    QTest::qWait(1200);
    CHECK(!r.active() && r.runs == 0 && r.opened == 1);
  }

  // the release comes while the list's loop still runs
  {
    Rig r;
    r.openList([&] {
      send(&r.bystander, QEvent::MouseButtonPress, r.arrow());
      send(&r.bystander, QEvent::MouseButtonRelease, r.arrow());
      CHECK(r.seen.presses == 0 && r.seen.releases == 0);
    });
    send(&r.bystander, QEvent::MouseButtonRelease, r.arrow());
    CHECK(r.seen.releases == 1);
  }

  // a release that never comes is waited for a second, no longer
  {
    Rig r;
    r.openList([&] {
      send(&r.bystander, QEvent::MouseButtonPress, r.arrow());
    });
    QTest::qWait(1200);
    send(&r.bystander, QEvent::MouseButtonRelease, r.arrow());
    send(&r.bystander, QEvent::MouseButtonPress, r.arrow());
    CHECK(r.seen.releases == 1 && r.seen.presses == 1);
  }

  // the button deleted while its list is open
  {
    Rig r;
    QPointer<RunMenuToolButton> button = r.button;
    r.openList([&] {
      delete r.button;
      r.menu.hide();
    });
    CHECK(button.isNull());
    send(&r.bystander, QEvent::MouseButtonPress, QPoint(1, 1));
    CHECK(r.seen.presses == 1);
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  app.setStyle("Fusion");
  // the offscreen platform has a cursor of its own
  if (QGuiApplication::platformName() != "offscreen") {
    CHECK(false);
    return kit::finish("runmenubutton_test");
  }
  sides();
  opening();
  dismissing();
  return kit::finish("runmenubutton_test");
}
