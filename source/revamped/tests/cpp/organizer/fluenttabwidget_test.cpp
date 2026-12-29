// MO2 Revamped: tests for the tabs with the Windows 11 selection pill (fluenttabwidget.cpp)
// (not shipped): the pill under the selected tab as tabs change, move, come and go, its
// color, and the fade from the page that was showing when the mouse or the keyboard changes
// tabs. The pill is read from pictures of the bar. Offscreen: the mouse is never moved.
// Build and run: coverage.ps1 -Only organizer -OnlyTests fluenttabwidget_test
#include "testkit.h"

#include "fluentmotion.h"
#include "fluenttabwidget.h"

#include <QApplication>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QPointer>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QTest>

namespace
{
const QColor Pill(250, 0, 250);

void pump()
{
  for (int i = 0; i < 3; ++i) {
    QApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
}

// where the pill's color is in a picture of the bar
QRect pillIn(QWidget& bar, const QColor& color = Pill)
{
  const QImage image = bar.grab().toImage().convertToFormat(QImage::Format_ARGB32);
  QRect found;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      if (image.pixelColor(x, y).rgb() == color.rgb()) {
        found |= QRect(x, y, 1, 1);
      }
    }
  }
  return found;
}

// 16 x 3, centered under the tab, just above its bottom
bool under(const QRect& pill, const QRect& tab)
{
  return !pill.isNull() && qAbs(pill.center().x() - tab.center().x()) <= 1 &&
         pill.width() >= 13 && pill.width() <= 17 && pill.height() >= 1 &&
         pill.height() <= 4 && pill.bottom() <= tab.bottom() &&
         pill.top() >= tab.bottom() - 5;
}

void testColor()
{
  FluentTabBar bar;
  CHECK(bar.indicatorColor() == QColor(0x00, 0x5F, 0xB8));
  CHECK(!bar.drawBase() && !bar.expanding());
  bar.setIndicatorColor(Pill);
  CHECK(bar.indicatorColor() == Pill);
  // the theme sets it
  bar.setStyleSheet("FluentTabBar { qproperty-indicatorColor: #102030; }");
  bar.addTab("one");
  bar.show();
  pump();
  CHECK(bar.indicatorColor() == QColor(0x10, 0x20, 0x30));
}

void testBar()
{
  FluentMotion::setLevel(FluentMotion::Level::Off);
  FluentTabBar bar;
  bar.setIndicatorColor(Pill);
  // no tabs: no pill
  bar.resize(400, 40);
  bar.show();
  pump();
  CHECK(pillIn(bar).isNull());

  bar.addTab("Plugins");
  bar.addTab("A much longer title");
  bar.addTab("Saves");
  bar.resize(bar.sizeHint());
  pump();
  CHECK(under(pillIn(bar), bar.tabRect(0)));
  bar.setCurrentIndex(2);
  CHECK(under(pillIn(bar), bar.tabRect(2)));

  // tabs change width, go before it and away
  bar.setTabText(1, "x");
  bar.resize(bar.sizeHint());
  pump();
  CHECK(under(pillIn(bar), bar.tabRect(2)));
  bar.insertTab(0, "New");
  bar.resize(bar.sizeHint());
  pump();
  CHECK(bar.currentIndex() == 3);
  CHECK(under(pillIn(bar), bar.tabRect(3)));
  bar.removeTab(3);
  pump();
  CHECK(under(pillIn(bar), bar.tabRect(bar.currentIndex())));

  // disabled: the pill is the disabled text's color
  QPalette palette = bar.palette();
  palette.setColor(QPalette::Disabled, QPalette::Text, QColor(0, 250, 0));
  bar.setPalette(palette);
  bar.setEnabled(false);
  CHECK(pillIn(bar).isNull());
  CHECK(under(pillIn(bar, QColor(0, 250, 0)), bar.tabRect(bar.currentIndex())));
  bar.setEnabled(true);

  while (bar.count() > 0) {
    bar.removeTab(0);
  }
  pump();
  CHECK(pillIn(bar).isNull());
}

void testHiddenBar()
{
  FluentMotion::setLevel(FluentMotion::Level::Standard);
  FluentTabBar bar;
  bar.setIndicatorColor(Pill);
  bar.addTab("one");
  bar.addTab("two");
  bar.resize(bar.sizeHint());
  // changed while hidden: it is there when the bar shows
  bar.setCurrentIndex(1);
  bar.show();
  pump();
  CHECK(under(pillIn(bar), bar.tabRect(1)));
  FluentMotion::setLevel(FluentMotion::Level::Off);
}

void testSlides()
{
  FluentMotion::setLevel(FluentMotion::Level::Standard);
  FluentTabBar bar;
  bar.setIndicatorColor(Pill);
  bar.addTab("the first of the tabs");
  bar.addTab("the second of the tabs");
  bar.addTab("the third of the tabs");
  bar.resize(bar.sizeHint());
  bar.show();
  pump();
  CHECK(under(pillIn(bar), bar.tabRect(0)));
  bar.setCurrentIndex(2);
  // on its way: neither under the old tab nor yet under the new one
  QTest::qWait(40);
  const QRect between = pillIn(bar);
  CHECK(!between.isNull() && between.center().x() > bar.tabRect(0).center().x() &&
        between.center().x() < bar.tabRect(2).center().x());
  QTest::qWait(600);
  CHECK(under(pillIn(bar), bar.tabRect(2)));
  // a new layout while it slides puts it in place at once
  bar.setCurrentIndex(0);
  bar.insertTab(3, "four");
  CHECK(under(pillIn(bar), bar.tabRect(0)));
  QTest::qWait(400);
  CHECK(under(pillIn(bar), bar.tabRect(0)));
  FluentMotion::setLevel(FluentMotion::Level::Off);
}

struct Tabs
{
  FluentTabWidget tabs;

  Tabs()
  {
    for (const char* name : {"first", "second", "third"}) {
      auto* page = new QLabel(name);
      page->setFocusPolicy(Qt::StrongFocus);
      tabs.addTab(page, name);
    }
    tabs.resize(400, 300);
  }

  QStackedWidget* pages() const { return tabs.findChild<QStackedWidget*>(); }

  // the pictures of an old page fading out over the pages
  QList<QLabel*> fading() const
  {
    QList<QLabel*> found;
    for (auto* l : pages()->findChildren<QLabel*>(Qt::FindDirectChildrenOnly)) {
      if (l->graphicsEffect() != nullptr) {
        found << l;
      }
    }
    return found;
  }
  // lets a fade end
  void settle() const
  {
    QTest::qWait(500);
    pump();
  }
  void press(int tab, Qt::MouseButton button = Qt::LeftButton)
  {
    QTest::mouseClick(tabs.tabBar(), button, {}, tabs.tabBar()->tabRect(tab).center());
  }
};

// A grab repaints the outgoing page synchronously. Count only the time
// inside the key event, before any queued window updates are processed.
struct PagePaintCounter : QObject
{
  int paints = 0;
  bool eventFilter(QObject*, QEvent* e) override
  {
    if (e->type() == QEvent::Paint) {
      ++paints;
    }
    return false;
  }
};

void testWidget()
{
  FluentMotion::setLevel(FluentMotion::Level::Off);
  Tabs t;
  auto* bar = qobject_cast<FluentTabBar*>(t.tabs.tabBar());
  CHECK(bar != nullptr);
  bar->setIndicatorColor(Pill);
  t.tabs.show();
  pump();
  CHECK(under(pillIn(*bar), bar->tabRect(0)));
  // without animations pages change at once
  t.press(1);
  CHECK(t.tabs.currentIndex() == 1);
  CHECK(under(pillIn(*bar), bar->tabRect(1)));
  CHECK(t.fading().isEmpty());

  pump();
  PagePaintCounter oldPage;
  t.tabs.currentWidget()->installEventFilter(&oldPage);
  QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
  QApplication::sendEvent(bar, &right);
  CHECK(t.tabs.currentIndex() == 2);
  CHECK(oldPage.paints == 0);
  CHECK(t.fading().isEmpty());
}

void testFade()
{
  FluentMotion::setLevel(FluentMotion::Level::Standard);
  Tabs t;

  // not on screen: no picture to take
  t.press(1);
  CHECK(t.tabs.currentIndex() == 1);
  CHECK(t.fading().isEmpty());
  t.tabs.setCurrentIndex(0);

  t.tabs.show();
  pump();
  t.settle();

  // An unrelated Ctrl shortcut should not arm a later programmatic fade.
  PagePaintCounter oldPage;
  t.tabs.currentWidget()->installEventFilter(&oldPage);
  QKeyEvent ctrl(QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier);
  QApplication::sendEvent(t.tabs.tabBar(), &ctrl);
  CHECK(oldPage.paints == 0);
  t.tabs.setCurrentIndex(1);
  CHECK(t.fading().isEmpty());
  t.tabs.setCurrentIndex(0);
  t.tabs.currentWidget()->removeEventFilter(&oldPage);

  // a click on another tab: the page that was showing fades out over the new one
  t.press(1);
  CHECK(t.tabs.currentIndex() == 1);
  CHECK(t.fading().size() == 1);
  if (t.fading().size() == 1) {
    QLabel* picture = t.fading().first();
    CHECK(picture->geometry() == t.pages()->rect());
    CHECK(!picture->pixmap().isNull());
  }
  // Two more selections without letting the first fade finish. Keep the
  // latest overlay and release every superseded picture on deferred deletion.
  QPointer<QLabel> original = t.fading().value(0);
  t.press(2);
  CHECK(t.tabs.currentIndex() == 2);
  CHECK(t.fading().size() == 1);
  t.press(1);
  CHECK(t.tabs.currentIndex() == 1);
  CHECK(t.fading().size() == 1);
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(original.isNull());
  t.settle();
  CHECK(t.fading().isEmpty());

  // the picture is used once: a change by the program has none
  t.tabs.setCurrentIndex(2);
  CHECK(t.fading().isEmpty());

  // the other buttons don't select, nor does the current tab or the space after the tabs
  t.press(0, Qt::RightButton);
  t.press(2);
  QTest::mouseClick(t.tabs.tabBar(), Qt::LeftButton, {},
                    QPoint(t.tabs.tabBar()->width() + 20, 5));
  CHECK(t.tabs.currentIndex() == 2);
  t.tabs.setCurrentIndex(0);
  CHECK(t.fading().isEmpty());

  // the arrows on the bar
  QTest::keyClick(t.tabs.tabBar(), Qt::Key_Right);
  CHECK(t.tabs.currentIndex() == 1);
  CHECK(t.fading().size() == 1);
  t.settle();
  QTest::keyClick(t.tabs.tabBar(), Qt::Key_Left);
  CHECK(t.tabs.currentIndex() == 0);
  CHECK(t.fading().size() == 1);
  t.settle();

  // Ctrl+Tab with the bar focused
  QTest::keyClick(t.tabs.tabBar(), Qt::Key_Tab, Qt::ControlModifier);
  CHECK(t.tabs.currentIndex() == 1);
  CHECK(t.fading().size() == 1);
  t.settle();

  // another key takes no picture
  QTest::keyClick(t.tabs.tabBar(), Qt::Key_A);
  t.tabs.setCurrentIndex(0);
  CHECK(t.fading().isEmpty());
  FluentMotion::setLevel(FluentMotion::Level::Off);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QApplication::setStyle(QStyleFactory::create("Fusion"));

  testColor();
  testBar();
  testHiddenBar();
  testSlides();
  testWidget();
  testFade();

  return kit::finish("fluenttabwidget_test");
}
