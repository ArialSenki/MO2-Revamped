// MO2 Revamped: tests for the Windows 11 scroll bars (fluentscrollbar.cpp) (not shipped):
// taking over a bar, the painter that follows it, the line at rest and the thumb with its
// arrows under the mouse and while it is dragged, the moment before it folds back, both
// directions, a disabled bar and one with nothing to scroll. What is painted is read from
// pictures of the painter; the mouse is never moved. coverage.ps1 runs it on a private
// desktop (the arrows are glyphs of Windows' icon fonts).
// Build and run: coverage.ps1 -Only organizer -OnlyTests fluentscrollbar_test
#include "testkit.h"

#include "fluentmotion.h"
#include "fluentscrollbar.h"

#include <QApplication>
#include <QEnterEvent>
#include <QImage>
#include <QProxyStyle>
#include <QScrollBar>
#include <QStyleFactory>
#include <QStyleOptionSlider>
#include <QTest>

#include <memory>

namespace
{
constexpr int Across = 14;
constexpr int Along  = 200;

void pump()
{
  for (int i = 0; i < 3; ++i) {
    QApplication::processEvents();
  }
}

void enter(QScrollBar& bar)
{
  const QPointF at(3, 100);
  QEnterEvent e(at, at, at);
  QApplication::sendEvent(&bar, &e);
}

void leave(QScrollBar& bar)
{
  QEvent e(QEvent::Leave);
  QApplication::sendEvent(&bar, &e);
}

struct Bar
{
  QWidget host;
  QScrollBar bar;
  FluentScrollBarPainter* painter = nullptr;

  explicit Bar(Qt::Orientation orientation = Qt::Vertical) : bar(orientation, &host)
  {
    const bool vertical = orientation == Qt::Vertical;
    host.resize(Along + 20, Along + 20);
    bar.setGeometry(0, 0, vertical ? Across : Along, vertical ? Along : Across);
    bar.setRange(0, 100);
    bar.setPageStep(100);
    FluentScrollBar::attach(&bar);
    painter = bar.findChild<FluentScrollBarPainter*>();
    host.show();
    pump();
  }

  // only what the painter draws
  QImage picture()
  {
    QImage image(painter->size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    painter->render(&image, QPoint(), QRegion(), QWidget::RenderFlags());
    return image;
  }

  QRect slider() const
  {
    QStyleOptionSlider option;
    option.initFrom(&bar);
    option.subControls    = QStyle::SC_All;
    option.orientation    = bar.orientation();
    option.minimum        = bar.minimum();
    option.maximum        = bar.maximum();
    option.sliderPosition = bar.sliderPosition();
    option.sliderValue    = bar.value();
    option.singleStep     = bar.singleStep();
    option.pageStep       = bar.pageStep();
    if (bar.orientation() == Qt::Horizontal) {
      option.state |= QStyle::State_Horizontal;
    }
    return bar.style()->subControlRect(QStyle::CC_ScrollBar, &option,
                                       QStyle::SC_ScrollBarSlider, &bar);
  }

  // how opaque the picture is across the bar, level with the middle of the thumb
  int alphaAt(int across)
  {
    const QImage image = picture();
    const QPoint mid   = slider().center();
    return bar.orientation() == Qt::Vertical ? image.pixelColor(across, mid.y()).alpha()
                                             : image.pixelColor(mid.x(), across).alpha();
  }

  // at rest: a line of 2 px, 1 px from the outer edge, and nothing else
  bool atRest()
  {
    return alphaAt(2) == 0 && alphaAt(7) == 0 && alphaAt(9) == 0 && alphaAt(11) > 60 &&
           alphaAt(12) > 60 && alphaAt(13) == 0;
  }
  // open: a thumb of 6 px, 2 px from the edge, on a faint track
  bool open()
  {
    const int track = alphaAt(3);
    return alphaAt(0) == 0 && track > 0 && track < 40 && alphaAt(7) > 60 &&
           alphaAt(10) > 60 && alphaAt(12) < 40;
  }
  // a solid arrow at the start and at the end of the bar, beside where the thumb runs
  bool arrows()
  {
    const bool vertical = bar.orientation() == Qt::Vertical;
    const QImage image  = picture();
    int found[2]        = {0, 0};
    for (int end = 0; end < 2; ++end) {
      for (int along = 0; along < Across; ++along) {
        for (int across = 2; across < Across - 2; ++across) {
          const int at = end == 0 ? along : Along - 1 - along;
          if (image.pixelColor(vertical ? across : at, vertical ? at : across).alpha() >
              90) {
            ++found[end];
          }
        }
      }
    }
    return found[0] > 3 && found[1] > 3;
  }
};

bool anyPaint(const QImage& image, const QRect& area)
{
  for (int y = area.top(); y <= area.bottom(); ++y) {
    for (int x = area.left(); x <= area.right(); ++x) {
      if (image.pixelColor(x, y).alpha() > 0) {
        return true;
      }
    }
  }
  return false;
}

void testAttach()
{
  FluentScrollBar::attach(nullptr);

  QScrollBar bar(Qt::Vertical);
  CHECK(!bar.property("fluentScroll").toBool());
  FluentScrollBar::attach(&bar);
  CHECK(bar.property("fluentScroll").toBool());
  FluentScrollBar::attach(&bar);
  CHECK(bar.findChildren<FluentScrollBarPainter*>().size() == 1);
  auto* painter = bar.findChild<FluentScrollBarPainter*>();
  CHECK(painter != nullptr && painter->parentWidget() == &bar);
  CHECK(painter->objectName() == "fluentScrollBarPainter");
  // the bar keeps the mouse and the keyboard
  CHECK(painter->testAttribute(Qt::WA_TransparentForMouseEvents));
  CHECK(painter->focusPolicy() == Qt::NoFocus);
}

void testFollowsTheBar()
{
  Bar t;
  CHECK(t.painter->isVisible());
  CHECK(t.painter->geometry() == t.bar.rect());
  t.bar.resize(Across, 150);
  pump();
  CHECK(t.painter->geometry() == t.bar.rect());

  // a widget added over it goes under the painter again
  auto* later = new QWidget(&t.bar);
  later->show();
  QEvent layout(QEvent::LayoutRequest);
  QApplication::sendEvent(&t.bar, &layout);
  CHECK(t.bar.children().last() == t.painter);
  // other events of the bar, and events of other objects, are left alone
  QEvent other(QEvent::User);
  QApplication::sendEvent(&t.bar, &other);
  CHECK(t.painter->geometry() == t.bar.rect());
}

void testRestAndHover()
{
  FluentMotion::setLevel(FluentMotion::Level::Off);
  Bar t;
  CHECK(t.atRest());

  // the thumb follows the value
  const int top = t.slider().top();
  CHECK(t.picture().pixelColor(11, top + 4).alpha() > 60);
  t.bar.setValue(100);
  pump();
  CHECK(t.slider().top() > top);
  CHECK(t.picture().pixelColor(11, top + 4).alpha() == 0);
  CHECK(t.atRest());
  t.bar.setValue(0);

  // at rest there are no arrows
  CHECK(!t.arrows());

  enter(t.bar);
  pump();
  CHECK(t.open());
  CHECK(t.arrows());
  enter(t.bar);
  pump();
  CHECK(t.open());

  // it stays a moment after the mouse leaves
  leave(t.bar);
  QTest::qWait(150);
  CHECK(t.open());
  // back before that: it stays open
  enter(t.bar);
  QTest::qWait(700);
  CHECK(t.open());
  leave(t.bar);
  QTest::qWait(800);
  CHECK(t.atRest());
}

void testDragging()
{
  FluentMotion::setLevel(FluentMotion::Level::Off);
  Bar t;
  const int resting = t.alphaAt(11);

  // dragged: open, and darker
  t.bar.setSliderDown(true);
  pump();
  CHECK(t.open());
  const int pressed = t.alphaAt(7);
  // the mouse leaves with the thumb held: it stays open
  leave(t.bar);
  QTest::qWait(700);
  CHECK(t.open());
  t.bar.setSliderDown(false);
  const int released = t.alphaAt(7);
  CHECK(pressed > released && released > 60 && resting > 60);
  QTest::qWait(800);
  CHECK(t.atRest());

  // let go with the mouse still over it: it stays
  enter(t.bar);
  t.bar.setSliderDown(true);
  t.bar.setSliderDown(false);
  QTest::qWait(700);
  CHECK(t.open());
  // held again while it waits to fold back
  leave(t.bar);
  t.bar.setSliderDown(true);
  QTest::qWait(700);
  CHECK(t.open());
  t.bar.setSliderDown(false);
  QTest::qWait(800);
  CHECK(t.atRest());
}

void testAnimated()
{
  FluentMotion::setLevel(FluentMotion::Level::Standard);
  Bar t;
  CHECK(t.atRest());
  enter(t.bar);
  enter(t.bar);
  QTest::qWait(600);
  CHECK(t.open());
  leave(t.bar);
  QTest::qWait(1100);
  CHECK(t.atRest());
  // on its way open when the mouse comes and goes
  enter(t.bar);
  QTest::qWait(30);
  t.picture();
  leave(t.bar);
  QTest::qWait(1100);
  CHECK(t.atRest());
  FluentMotion::setLevel(FluentMotion::Level::Off);
}

void testLooks()
{
  FluentMotion::setLevel(FluentMotion::Level::Off);
  Bar t;
  const int enabled = t.alphaAt(11);
  t.bar.setEnabled(false);
  const int disabled = t.alphaAt(11);
  CHECK(disabled > 0 && disabled < enabled * 2 / 3);
  t.bar.setEnabled(true);
  CHECK(t.alphaAt(11) == enabled);

  // a dark theme draws it stronger
  qApp->setProperty("revampedDark", true);
  CHECK(t.alphaAt(11) > enabled);
  enter(t.bar);
  pump();
  CHECK(t.open());
  qApp->setProperty("revampedDark", false);

  // nothing to scroll: nothing is drawn
  t.bar.setRange(0, 0);
  pump();
  CHECK(!anyPaint(t.picture(), t.painter->rect()));
}

void testHorizontal()
{
  FluentMotion::setLevel(FluentMotion::Level::Off);
  Bar t(Qt::Horizontal);
  CHECK(t.painter->geometry() == t.bar.rect());
  // along the bottom edge
  CHECK(t.atRest());
  enter(t.bar);
  pump();
  CHECK(t.open());
  CHECK(t.arrows());
  leave(t.bar);
  QTest::qWait(800);
  CHECK(t.atRest());
}

// a style without a thumb or without arrows
class PartlessStyle : public QProxyStyle
{
public:
  bool noSlider = false;
  PartlessStyle() : QProxyStyle(QStyleFactory::create("Fusion")) {}

  QRect subControlRect(ComplexControl control, const QStyleOptionComplex* option,
                       SubControl part, const QWidget* widget) const override
  {
    if (control == CC_ScrollBar) {
      if (part == SC_ScrollBarSlider && noSlider) {
        return QRect();
      }
      if (part == SC_ScrollBarSubLine || part == SC_ScrollBarAddLine) {
        return QRect();
      }
    }
    return QProxyStyle::subControlRect(control, option, part, widget);
  }
};

void testOtherStyles()
{
  FluentMotion::setLevel(FluentMotion::Level::Off);
  PartlessStyle style;
  Bar t;
  t.bar.setStyle(&style);
  enter(t.bar);
  pump();
  CHECK(t.open());
  // a style that places no arrows
  CHECK(!t.arrows());
  style.noSlider     = true;
  const QImage image = t.picture();
  CHECK(!anyPaint(image, t.painter->rect()));
  t.bar.setStyle(nullptr);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QApplication::setStyle(QStyleFactory::create("Fusion"));
  QPalette palette = QApplication::palette();
  palette.setColor(QPalette::WindowText, Qt::black);
  QApplication::setPalette(palette);

  testAttach();
  testFollowsTheBar();
  testRestAndHover();
  testDragging();
  testAnimated();
  testLooks();
  testHorizontal();
  testOtherStyles();

  return kit::finish("fluentscrollbar_test");
}
