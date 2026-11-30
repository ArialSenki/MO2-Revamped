// MO2 Revamped: tests for fluentmotion.cpp (not shipped), the program's animations: the
// levels and their frame rates, the timer every animation advances on, the main window's
// screen, the entrances of popups and pages, the exits, the picture laid over the windows
// while the theme changes and the turning chevron of a button with a menu. Windows'
// "Animation effects" setting is a stand-in; the screen's refresh rate is changed on Qt's
// offscreen platform, which has a screen of its own. fluentmotion.cpp is part of this source.
// Build and run: coverage.ps1 -Only organizer -OnlyTests fluentmotion_test
#include "fluentmotion.h"
#include "fluenticons.h"
#include "fluentmotion_fakes.h"

#include "testkit.h"
#include "testlog.h"

#include <QApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QStyle>
#include <QTest>
#include <QThread>
#include <QToolButton>
#include <QVariantAnimation>
#include <QWindow>

#include <qpa/qwindowsysteminterface.h>

#include <vector>

#include <Windows.h>
#include <dwmapi.h>

// Windows' "Animation effects": 1 on, 0 off, -1 the question fails
static int g_systemAnimations = 1;
static BOOL WINAPI testSystemParametersInfo(UINT action, UINT, PVOID value, UINT)
{
  if (action != SPI_GETCLIENTAREAANIMATION || g_systemAnimations < 0) {
    return FALSE;
  }
  *static_cast<BOOL*>(value) = g_systemAnimations;
  return TRUE;
}

#undef SystemParametersInfoW
#define SystemParametersInfoW testSystemParametersInfo
#include "fluentmotion.cpp"
#undef SystemParametersInfoW

using FluentMotion::Level;

namespace
{
bool until(const std::function<bool()>& done, int ms = 5000)
{
  return QTest::qWaitFor(done, ms);
}

// a window of one color
void paintWith(QWidget& w, const QColor& color)
{
  QPalette p = w.palette();
  p.setColor(QPalette::Window, color);
  w.setPalette(p);
  w.setAutoFillBackground(true);
}

QColor shown(QWidget& w, const QPoint& at)
{
  return w.grab().toImage().pixelColor(at);
}

QList<QWidget*> pictures(const QWidget& w)
{
  return w.findChildren<QWidget*>("fluentWindowPicture", Qt::FindDirectChildrenOnly);
}

// a window of a screen that says it has no pixels: its picture comes out empty
class Unpicturable : public QWidget
{
protected:
  int metric(PaintDeviceMetric m) const override
  {
    switch (m) {
    case PdmDevicePixelRatio:
    case PdmDevicePixelRatioScaled:
    case PdmDevicePixelRatioF_EncodedA:
    case PdmDevicePixelRatioF_EncodedB:
      return 0;
    default:
      return QWidget::metric(m);
    }
  }
};

// the one animation under an object, held at a moment of it (ms); null if there is none
QVariantAnimation* heldAt(const QObject* owner, int ms)
{
  if (owner == nullptr) {
    return nullptr;
  }
  const auto found = owner->findChildren<QVariantAnimation*>();
  if (found.size() != 1) {
    return nullptr;
  }
  found.first()->pause();
  found.first()->setCurrentTime(ms);
  return found.first();
}

// ---- before there is a program

void withoutApplication()
{
  CHECK(FluentMotion::monitorRate() == 60);
  FluentMotion::setLevel(Level::Monitor);
  CHECK(FluentMotion::level() == Level::Monitor && FluentMotion::enabled());
  // no driver yet: the rate the level asks for
  CHECK(FluentMotion::frameRate() == 60);
  FluentMotion::setLevel(Level::Saver);
  CHECK(FluentMotion::frameRate() == 30);
  FluentMotion::setLevel(Level::Standard);
}

// ---- the levels

void levels()
{
  kit::logLines().clear();
  // the first change with a program installs the timer; the same rate isn't news
  FluentMotion::setLevel(Level::Standard);
  CHECK(FluentMotion::frameRate() == 60);
  FluentMotion::setLevel(Level::Saver);
  CHECK(kit::logHas("animations: saver (30 frames a second; screen '"));
  CHECK(FluentMotion::frameRate() == 30);
  FluentMotion::setLevel(Level::Saver);
  CHECK(!kit::logHas("animations: saver"));
  FluentMotion::setEnabled(false);
  CHECK(!FluentMotion::enabled() && FluentMotion::level() == Level::Off);
  CHECK(FluentMotion::frameRate() == 0);
  CHECK(kit::logHas("animations: off (0 frames a second"));
  FluentMotion::setEnabled(false);
  // turned on again: the level it had
  FluentMotion::setEnabled(true);
  CHECK(FluentMotion::level() == Level::Saver && FluentMotion::frameRate() == 30);
  FluentMotion::setEnabled(true);
  CHECK(FluentMotion::level() == Level::Saver);
  FluentMotion::setLevel(Level::Standard);
  CHECK(kit::logHas("animations: standard (60 frames a second"));

  const std::pair<Level, const char*> keys[] = {{Level::Off, "off"},
                                                {Level::Saver, "saver"},
                                                {Level::Standard, "standard"},
                                                {Level::Monitor, "monitor"}};
  for (const auto& [level, key] : keys) {
    CHECK(FluentMotion::levelKey(level) == key);
    CHECK(FluentMotion::levelFromKey(QString(key).toUpper()) == level);
  }
  CHECK(FluentMotion::levelFromKey("fast") == Level::Standard);
  CHECK(FluentMotion::levelFromKey("") == Level::Standard);
}

// ---- the timer the animations advance on

// the moments (ms) an animation of `length` ms was drawn at; `atFrame` runs in each
std::vector<qint64> drawn(int length, const std::function<void(int)>& atFrame = {})
{
  QObject owner;
  QVariantAnimation* animation = FluentMotion::createAnimation(&owner);
  CHECK(animation->parent() == &owner &&
        animation->easingCurve().type() == QEasingCurve::OutCubic);
  animation->setStartValue(0.0);
  animation->setEndValue(1000000.0);
  animation->setEasingCurve(QEasingCurve::Linear);
  animation->setDuration(length);
  std::vector<qint64> moments;
  QElapsedTimer clock;
  clock.start();
  QObject::connect(animation, &QVariantAnimation::valueChanged, &owner,
                   [&](const QVariant&) {
                     moments.push_back(clock.elapsed());
                     if (atFrame) {
                       atFrame(static_cast<int>(moments.size()));
                     }
                   });
  animation->start();
  CHECK(until([&] {
    return animation->state() == QAbstractAnimation::Stopped;
  }));
  QCoreApplication::processEvents();
  return moments;
}

void pacing()
{
  FluentMotion::setLevel(Level::Saver);
  kit::logLines().clear();
  const auto saver = drawn(600);
  // 30 a second: about 18 frames in 600 ms
  CHECK(saver.size() >= 10 && saver.size() <= 22);
  // the timer's statistics (MO2R_ANIMATION_STATS), written as it stops
  CHECK(until([] {
    return kit::logHas("a second, set to 30)", false);
  }));
  CHECK(kit::logHas("animations: "));

  FluentMotion::setLevel(Level::Standard);
  const auto standard = drawn(600);
  CHECK(standard.size() >= 24 && standard.size() <= 42);
  CHECK(standard.size() > saver.size() + 6);

  // a busy moment: the frames it missed aren't drawn in a burst afterwards
  FluentMotion::setLevel(Level::Saver);
  const auto late = drawn(900, [](int frame) {
    if (frame == 5) {
      QThread::msleep(250);
    }
  });
  CHECK(late.size() > 8);
  int burst = 0;
  for (std::size_t i = 6; i < late.size() && i < 12; ++i) {
    burst += late[i] - late[i - 1] < 12 ? 1 : 0;
  }
  CHECK(burst <= 1);

  // an animation of no length, or with animations off, is at its end at once
  QObject owner;
  QVariantAnimation* jump = FluentMotion::createAnimation(&owner);
  QList<qreal> values;
  QObject::connect(jump, &QVariantAnimation::valueChanged, &owner,
                   [&values](const QVariant& v) {
                     values << v.toReal();
                   });
  FluentMotion::start(jump, 0.0, 5.0, 0);
  CHECK(jump->duration() == 0 && jump->currentValue().toReal() == 5.0);
  CHECK(!values.isEmpty() && values.last() == 5.0 && !values.contains(0.0));
  FluentMotion::setEnabled(false);
  FluentMotion::start(jump, 5.0, 9.0, 400);
  CHECK(jump->duration() == 0 && jump->currentValue().toReal() == 9.0);
  CHECK(jump->state() == QAbstractAnimation::Stopped);
  FluentMotion::setEnabled(true);
  FluentMotion::start(jump, 9.0, 1.0);
  CHECK(jump->duration() == FluentMotion::Normal &&
        jump->state() == QAbstractAnimation::Running &&
        jump->currentValue().toReal() > 8.0);
  jump->stop();
  QTest::qWait(80);

  // the timer taken away in the middle of a frame: it asks for no more of them
  bool taken = false;
  const auto gone = drawn(300, [&taken](int frame) {
    if (frame == 3) {
      FluentMotion::g_driver->uninstall();
      taken = !FluentMotion::g_driver->isRunning();
    }
  });
  CHECK(taken && gone.size() > 3);
  FluentMotion::g_driver->install();
  kit::logLines().clear();
  CHECK(drawn(300).size() <= 14);
  CHECK(until([] {
    return kit::logHas("a second, set to 30)", false);
  }));
  FluentMotion::setLevel(Level::Standard);
}

// ---- the main window's screen

void screens()
{
  QScreen* screen = QGuiApplication::primaryScreen();
  CHECK(screen != nullptr);
  const auto rate = [screen](qreal hz) {
    QWindowSystemInterface::handleScreenRefreshRateChange(screen, hz);
    QWindowSystemInterface::flushWindowSystemEvents();
    QCoreApplication::processEvents();
  };

  QWidget window;
  window.resize(320, 120);
  FluentMotion::followScreenOf(nullptr);
  FluentMotion::followScreenOf(&window);
  // the same window again: followed once
  FluentMotion::followScreenOf(&window);
  CHECK(FluentMotion::g_window == &window);
  const int followers = static_cast<int>(window.children().size());

  FluentMotion::setLevel(Level::Monitor);
  rate(144);
  CHECK(FluentMotion::monitorRate() == 144);
  CHECK(static_cast<int>(window.children().size()) == followers);

  // MO2R_ANIMATION_BENCH, once the window shows
  kit::logLines().clear();
  int paints = 0;
  struct Painted : QObject
  {
    int* count;
    bool eventFilter(QObject*, QEvent* e) override
    {
      *count += e->type() == QEvent::Paint ? 1 : 0;
      return false;
    }
  } painted;
  painted.count = &paints;
  window.installEventFilter(&painted);
  window.show();
  QCoreApplication::processEvents();
  // shown: its screen is followed, and a change of its rate applies by itself
  rate(120);
  CHECK(FluentMotion::frameRate() == 120);
  CHECK(kit::logHas("animations: monitor (120 frames a second"));
  rate(500);
  CHECK(FluentMotion::monitorRate() == 240 && FluentMotion::frameRate() == 240);
  rate(24);
  CHECK(FluentMotion::monitorRate() == 30 && FluentMotion::frameRate() == 30);
  rate(59.94);
  CHECK(FluentMotion::frameRate() == 60);

  // moved to another screen: that screen is asked again
  CHECK(window.windowHandle() != nullptr);
  FluentMotion::setLevel(Level::Standard);
  kit::logLines().clear();
  FluentMotion::g_logged = 0;
  emit window.windowHandle()->screenChanged(screen);
  CHECK(kit::logHas("animations: standard (60 frames a second"));
  // shown again with the same native window: nothing to follow anew
  window.hide();
  FluentMotion::g_logged = 0;
  window.show();
  CHECK(!kit::logHas("animations: standard"));
  FluentMotion::setLevel(Level::Monitor);

  // the bench: it starts a while after the window shows and logs its frames
  paints = 0;
  CHECK(until(
      [] {
        return kit::logHas("animation bench: start", false);
      },
      12000));
  CHECK(until(
      [] {
        return kit::logHas("animation bench: ", false) &&
               kit::logHas("a second, monitor at 60)", false);
      },
      4000));
  CHECK(paints > 20);
  QCoreApplication::processEvents();
  CHECK(window.findChildren<QVariantAnimation*>().isEmpty());
  rate(60);
  FluentMotion::setLevel(Level::Standard);

  // another window takes its place; without a length there is no bench
  qputenv("MO2R_ANIMATION_BENCH", "0");
  QWidget next;
  next.resize(100, 60);
  FluentMotion::followScreenOf(&next);
  CHECK(FluentMotion::g_window == &next);
  FluentMotion::g_logged = 0;
  kit::logLines().clear();
  next.show();
  QCoreApplication::processEvents();
  CHECK(kit::logHas("animations: standard (60 frames a second"));
  CHECK(next.findChildren<QVariantAnimation*>().isEmpty());
  // a window with a new native window of its own is asked about again
  next.hide();
  next.setWindowFlag(Qt::Tool);
  FluentMotion::g_logged = 0;
  next.show();
  QCoreApplication::processEvents();
  CHECK(next.windowHandle() != nullptr);
}

// ---- popups and windows

void popups()
{
  QDialog popup;
  popup.setGeometry(100, 100, 120, 60);
  popup.show();
  const QPoint home = popup.pos();
  const auto running = [&popup] {
    return popup.findChildren<QVariantAnimation*>("fluentPopupMotion",
                                                  Qt::FindDirectChildrenOnly);
  };

  FluentMotion::popIn(nullptr);
  QWidget child(&popup);
  child.move(5, 5);
  FluentMotion::popIn(&child);
  CHECK(child.pos() == QPoint(5, 5) && running().isEmpty());
  FluentMotion::setEnabled(false);
  FluentMotion::popIn(&popup);
  CHECK(popup.pos() == home && running().isEmpty());
  FluentMotion::setEnabled(true);

  FluentMotion::popIn(&popup, 20);
  CHECK(popup.windowOpacity() < 0.01);
  CHECK(popup.pos() == home - QPoint(0, 20));
  // half way through its 167 ms: most of the way there, as it slows down
  QVariantAnimation* held = heldAt(&popup, FluentMotion::Fast / 2);
  CHECK(held != nullptr);
  if (held == nullptr) {
    return;
  }
  CHECK(popup.windowOpacity() > 0.7 && popup.windowOpacity() < 0.97);
  CHECK(popup.pos().y() > home.y() - 20 && popup.pos().y() < home.y());
  held->resume();
  CHECK(until([&] {
    return running().isEmpty();
  }));
  CHECK(popup.windowOpacity() > 0.99 && popup.pos() == home);

  // a plain fade, and one animation at a time
  FluentMotion::popIn(&popup, 0);
  FluentMotion::popIn(&popup, 0);
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(running().size() == 1 && popup.pos() == home);
  CHECK(until([&] {
    return running().isEmpty();
  }));
  CHECK(popup.windowOpacity() > 0.99 && popup.pos() == home);

  // out: the window fades, then the caller is told, then it is opaque again
  qreal atDone = -1;
  int dones    = 0;
  FluentMotion::fadeOut(&popup, [&] {
    atDone = popup.windowOpacity();
    ++dones;
    popup.hide();
  });
  CHECK(dones == 0);
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  held = heldAt(&popup, FluentMotion::Fast * 3 / 4);
  CHECK(held != nullptr);
  if (held == nullptr) {
    return;
  }
  // leaving, it speeds up: still more than half there at three quarters
  CHECK(popup.windowOpacity() > 0.45 && popup.windowOpacity() < 0.7 && dones == 0);
  held->resume();
  CHECK(until([&] {
    return dones == 1;
  }));
  CHECK(atDone >= 0 && atDone < 0.01);
  CHECK(popup.windowOpacity() > 0.99 && !popup.isVisible());

  // nothing to fade: told at once
  FluentMotion::fadeOut(&popup, [&] {
    ++dones;
  });
  CHECK(dones == 2);
  FluentMotion::fadeOut(nullptr, [&] {
    ++dones;
  });
  CHECK(dones == 3);
  popup.show();
  FluentMotion::setEnabled(false);
  FluentMotion::fadeOut(&popup, [&] {
    ++dones;
  });
  CHECK(dones == 4);
  FluentMotion::fadeOut(&popup, {});
  CHECK(popup.windowOpacity() > 0.99);
  FluentMotion::setEnabled(true);
  // without anything to tell
  popup.show();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  FluentMotion::fadeOut(&popup, {});
  held = heldAt(&popup, FluentMotion::Fast * 3 / 4);
  CHECK(held != nullptr && popup.windowOpacity() < 0.7);
  if (held != nullptr) {
    held->resume();
  }
  CHECK(until([&] {
    return running().isEmpty();
  }));
  CHECK(popup.windowOpacity() > 0.99);
}

void crossFades()
{
  QWidget host;
  host.resize(120, 80);
  paintWith(host, QColor(0, 0, 255));
  QPixmap before(120, 80);
  before.fill(QColor(255, 0, 0));
  const auto cover = [&host] {
    return host.findChildren<QLabel*>();
  };
  // hidden, without a picture, without a host or with animations off: nothing
  FluentMotion::crossFade(&host, before);
  host.show();
  FluentMotion::crossFade(&host, QPixmap());
  FluentMotion::crossFade(nullptr, before);
  FluentMotion::setEnabled(false);
  FluentMotion::crossFade(&host, before);
  FluentMotion::setEnabled(true);
  CHECK(cover().isEmpty());

  FluentMotion::crossFade(&host, before);
  CHECK(cover().size() == 1);
  if (cover().isEmpty()) {
    return;
  }
  QPointer<QLabel> picture = cover().first();
  CHECK(picture->geometry() == host.rect() && picture->isVisible());
  CHECK(picture->testAttribute(Qt::WA_TransparentForMouseEvents));
  const QColor start = shown(host, QPoint(60, 40));
  CHECK(start.red() > 180 && start.blue() < 80);
  // part of the way, both show
  QVariantAnimation* held =
      heldAt(picture->graphicsEffect(), FluentMotion::Fast / 4);
  CHECK(held != nullptr);
  if (held == nullptr) {
    return;
  }
  const QColor mixed = shown(host, QPoint(60, 40));
  CHECK(mixed.red() > 40 && mixed.red() < 200 && mixed.blue() > 50);
  held->resume();
  CHECK(until([&] {
    return picture.isNull();
  }));
  CHECK(shown(host, QPoint(60, 40)) == QColor(0, 0, 255));
}

// ---- a theme change

void covering()
{
  const QColor red(200, 0, 0), blue(0, 0, 200);
  QWidget window;
  window.resize(140, 90);
  paintWith(window, red);
  window.show();
  // left alone: a hidden window, a minimized one, an empty one and a tooltip
  QWidget hidden;
  QWidget minimized;
  minimized.resize(60, 40);
  minimized.showMinimized();
  QWidget empty;
  empty.setMinimumSize(0, 0);
  empty.show();
  empty.resize(0, 0);
  QWidget tip(nullptr, Qt::ToolTip);
  tip.resize(60, 20);
  tip.show();
  QCoreApplication::processEvents();

  // nothing covered: what waits runs at once
  int ran = 0;
  FluentMotion::whenRevealed([&] {
    ++ran;
  });
  CHECK(ran == 1);
  FluentMotion::uncoverWindows();

  FluentMotion::coverWindows();
  CHECK(pictures(window).size() == 1);
  CHECK(pictures(hidden).isEmpty() && pictures(minimized).isEmpty() &&
        pictures(empty).isEmpty() && pictures(tip).isEmpty());
  if (pictures(window).isEmpty()) {
    return;
  }
  QPointer<QWidget> picture = pictures(window).first();
  CHECK(picture->isVisible() && picture->geometry() == window.rect());
  CHECK(picture->testAttribute(Qt::WA_TransparentForMouseEvents));
  CHECK(picture->testAttribute(Qt::WA_OpaquePaintEvent));
  // the theme changes under it: the window still shows what it was
  paintWith(window, blue);
  CHECK(shown(window, QPoint(70, 45)) == red);
  FluentMotion::whenRevealed([&] {
    ++ran;
    CHECK(!picture.isNull());
  });
  CHECK(ran == 1);

  // again before the first picture went: pictured as it is now
  FluentMotion::coverWindows();
  CHECK(picture.isNull() && pictures(window).size() == 1);
  picture = pictures(window).first();
  CHECK(shown(window, QPoint(70, 45)) == blue);
  paintWith(window, red);

  // uncovered: a moment later what waited runs, and the picture fades away
  FluentMotion::uncoverWindows();
  CHECK(ran == 1 && !picture.isNull());
  CHECK(until([&] {
    return ran == 2;
  }));
  CHECK(!picture.isNull() && picture->graphicsEffect() != nullptr);
  if (picture.isNull()) {
    return;
  }
  QVariantAnimation* held = heldAt(picture->graphicsEffect(), 100);
  CHECK(held != nullptr && held->duration() == 200);
  if (held == nullptr) {
    return;
  }
  // nothing waits any more, though the picture still fades
  FluentMotion::whenRevealed([&] {
    ++ran;
  });
  CHECK(ran == 3);
  // half way: the old picture and the window under it both show
  const QColor mixed = shown(window, QPoint(70, 45));
  CHECK(mixed.red() > 60 && mixed.blue() > 60);
  held->resume();
  CHECK(until([&] {
    return picture.isNull();
  }));
  CHECK(shown(window, QPoint(70, 45)) == red);

  // a newer change drops a picture that is fading
  FluentMotion::coverWindows();
  picture = pictures(window).first();
  FluentMotion::uncoverWindows();
  CHECK(until([&] {
    return picture.isNull() || picture->graphicsEffect() != nullptr;
  }));
  CHECK(!picture.isNull() &&
        heldAt(picture->graphicsEffect(), 20) != nullptr);
  FluentMotion::coverWindows();
  CHECK(picture.isNull() && pictures(window).size() == 1);

  // a change made before the earlier one's moment came: only the newer one counts
  picture = pictures(window).first();
  ran     = 0;
  FluentMotion::whenRevealed([&] {
    ++ran;
  });
  FluentMotion::uncoverWindows();
  FluentMotion::coverWindows();
  picture = pictures(window).first();
  QTest::qWait(150);
  CHECK(ran == 0 && !picture.isNull() && picture->graphicsEffect() == nullptr);
  FluentMotion::uncoverWindows();
  CHECK(until([&] {
    return picture.isNull();
  }));
  CHECK(ran == 1);

  // without animations, MO2's or Windows', the pictures go in one step
  for (const int how : {0, 1}) {
    FluentMotion::coverWindows();
    picture = pictures(window).first();
    if (how == 0) {
      FluentMotion::setEnabled(false);
    } else {
      g_systemAnimations = 0;
    }
    bool faded = false;
    FluentMotion::uncoverWindows();
    CHECK(until([&] {
      faded = faded || (!picture.isNull() && picture->graphicsEffect() != nullptr);
      return picture.isNull();
    }));
    CHECK(!faded);
    FluentMotion::setEnabled(true);
    g_systemAnimations = 1;
  }
  // Windows not answering counts as animations on
  g_systemAnimations = -1;
  FluentMotion::coverWindows();
  picture = pictures(window).first();
  FluentMotion::uncoverWindows();
  CHECK(until([&] {
    return picture.isNull() || picture->graphicsEffect() != nullptr;
  }));
  CHECK(!picture.isNull() && picture->graphicsEffect() != nullptr);
  CHECK(until([&] {
    return picture.isNull();
  }));
  g_systemAnimations = 1;

  // a window closed while covered takes its picture along
  {
    auto* other = new QWidget;
    other->resize(60, 40);
    other->show();
    FluentMotion::coverWindows();
    picture                    = pictures(window).first();
    QPointer<QWidget> otherOne = pictures(*other).value(0);
    CHECK(!otherOne.isNull());
    delete other;
    CHECK(otherOne.isNull());
    FluentMotion::uncoverWindows();
    CHECK(until([&] {
      return picture.isNull();
    }));
  }

  // a window that gives no picture is left as it is, the others are covered
  {
    Unpicturable blank;
    blank.resize(60, 40);
    blank.show();
    CHECK(blank.grab().isNull());
    FluentMotion::coverWindows();
    CHECK(pictures(blank).isEmpty());
    CHECK(pictures(window).size() == 1);
    picture = pictures(window).value(0);
    FluentMotion::uncoverWindows();
    CHECK(until([&] {
      return picture.isNull();
    }));
  }
}

// what a picture of a translucent window holds behind its see-through parts
void backdrops()
{
  for (const bool mica : {true, false}) {
    for (const bool dark : {true, false}) {
      qApp->setProperty("revampedDark", dark);
      QWidget window;
      window.setAttribute(Qt::WA_TranslucentBackground);
      window.setObjectName("see");
      window.setStyleSheet("QWidget#see { background: transparent; }");
      window.setProperty("fluentMica", mica);
      window.resize(80, 50);
      QWidget mark(&window);
      mark.setGeometry(0, 0, 10, 10);
      paintWith(mark, QColor(0, 200, 0));
      mark.setStyleSheet("background: rgb(0, 200, 0);");
      window.show();
      QCoreApplication::processEvents();
      FluentMotion::coverWindows();
      CHECK(pictures(window).size() == 1);
      if (pictures(window).isEmpty()) {
        continue;
      }
      QWidget* picture = pictures(window).first();
      CHECK(picture->testAttribute(Qt::WA_OpaquePaintEvent) == mica);
      // the picture alone, over nothing
      QImage image(window.size(), QImage::Format_ARGB32_Premultiplied);
      image.fill(Qt::transparent);
      picture->render(&image, QPoint(), QRegion(), QWidget::RenderFlags());
      CHECK(image.pixelColor(5, 5) == QColor(0, 200, 0));
      const QColor behind = image.pixelColor(40, 25);
      if (mica) {
        CHECK(behind == (dark ? QColor(0x20, 0x20, 0x20) : QColor(0xF3, 0xF3, 0xF3)));
      } else {
        CHECK(behind.alpha() == 0);
      }
      FluentMotion::uncoverWindows();
      CHECK(until([&] {
        return pictures(window).isEmpty();
      }));
    }
  }
  qApp->setProperty("revampedDark", false);
}

// ---- pages

void pages()
{
  QWidget window;
  window.resize(200, 160);
  QWidget page(&window);
  page.setGeometry(10, 20, 100, 80);
  const auto effect = [&page] {
    return qobject_cast<QGraphicsOpacityEffect*>(page.graphicsEffect());
  };
  FluentMotion::pageIn(nullptr);
  FluentMotion::pageIn(&page);
  CHECK(effect() == nullptr);
  window.show();
  FluentMotion::setEnabled(false);
  FluentMotion::pageIn(&page);
  CHECK(effect() == nullptr && page.pos() == QPoint(10, 20));
  FluentMotion::setEnabled(true);

  // a page with a web view switches at once
  {
    QWebView web(&page);
    FluentMotion::pageIn(&page);
    CHECK(effect() == nullptr && page.pos() == QPoint(10, 20));
  }
  QWidget plain(&page);

  FluentMotion::pageIn(&page, 40);
  CHECK(effect() != nullptr);
  if (effect() == nullptr) {
    return;
  }
  CHECK(effect()->opacity() < 0.05);
  CHECK(page.pos() == QPoint(10, 60));
  CHECK(page.property("fluentPageEnd").toPoint() == QPoint(10, 20));
  QVariantAnimation* held = heldAt(effect(), FluentMotion::Normal / 4);
  CHECK(held != nullptr);
  if (held == nullptr) {
    return;
  }
  // on its way up, and already more opaque than it has moved: the fade ends first
  CHECK(page.y() < 55 && page.y() > 20);
  CHECK(effect()->opacity() > (60.0 - page.y()) / 40.0 + 0.1);
  // switched to again before it ended: it still ends where it belongs
  QGraphicsOpacityEffect* first = effect();
  QPointer<QGraphicsOpacityEffect> gone = first;
  FluentMotion::pageIn(&page, 40);
  CHECK(gone.isNull());
  CHECK(page.pos() == QPoint(10, 60));
  CHECK(until([&] {
    return effect() == nullptr;
  }));
  CHECK(page.pos() == QPoint(10, 20));
  CHECK(!page.property("fluentPageEnd").isValid());
}

// ---- the chevron of a button with a menu

void chevrons()
{
  QWidget window;
  window.resize(200, 80);
  QToolButton button(&window);
  button.setGeometry(10, 10, 80, 30);
  button.setStyleSheet("QToolButton { background: white; border: 0; }"
                       "QToolButton::menu-indicator { image: none; width: 0; }");
  QPalette palette = button.palette();
  palette.setColor(QPalette::Active, QPalette::ButtonText, QColor(220, 0, 0));
  palette.setColor(QPalette::Inactive, QPalette::ButtonText, QColor(220, 0, 0));
  palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0, 0, 220));

  FluentMotion::animateMenuChevron(nullptr);
  // no menu: nothing
  FluentMotion::animateMenuChevron(&button);
  CHECK(!button.property("fluentChevron").toBool());

  QMenu menu;
  menu.addAction("one");
  button.setMenu(&menu);
  FluentMotion::animateMenuChevron(&button, 20.0, 0.0);
  FluentMotion::animateMenuChevron(&button, 20.0, 0.0);
  CHECK(button.property("fluentChevron").toBool());
  // as the program does, before the window shows
  window.show();
  QCoreApplication::processEvents();
  const auto chevrons = button.findChildren<QWidget*>("fluentMenuChevron");
  CHECK(chevrons.size() == 1);
  if (chevrons.isEmpty()) {
    return;
  }
  QWidget* chevron = chevrons.first();
  CHECK(chevron->testAttribute(Qt::WA_TransparentForMouseEvents));
  CHECK(chevron->geometry() == button.rect() && chevron->isVisible());
  button.resize(120, 40);
  CHECK(chevron->geometry() == QRect(0, 0, 120, 40));
  button.setPalette(palette);
  chevron->setPalette(palette);

  // what the chevron paints, and where
  const auto picture = [&] {
    QImage image(chevron->size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    chevron->render(&image, QPoint(), QRegion(), QWidget::RenderFlags());
    return image;
  };
  const auto inked = [](const QImage& image) {
    QRect box;
    for (int y = 0; y < image.height(); ++y) {
      for (int x = 0; x < image.width(); ++x) {
        if (qAlpha(image.pixel(x, y)) > 60) {
          box = box.isNull() ? QRect(x, y, 1, 1) : box.united(QRect(x, y, 1, 1));
        }
      }
    }
    return box;
  };
  // the weight above and below the glyph's middle line
  const auto lean = [&](const QImage& image) {
    const QRect box = inked(image);
    double sum = 0, weighted = 0;
    for (int y = box.top(); y <= box.bottom(); ++y) {
      for (int x = box.left(); x <= box.right(); ++x) {
        const int a = qAlpha(image.pixel(x, y));
        sum += a;
        weighted += a * (y - (box.top() + box.bottom()) / 2.0);
      }
    }
    return sum > 0 ? weighted / sum : 0.0;
  };
  const auto colorful = [](const QImage& image, bool red) {
    int n = 0;
    for (int y = 0; y < image.height(); ++y) {
      for (int x = 0; x < image.width(); ++x) {
        const QColor c = image.pixelColor(x, y);
        if (c.alpha() > 100 && (red ? c.red() > 150 && c.blue() < 60
                                    : c.blue() > 150 && c.red() < 60)) {
          ++n;
        }
      }
    }
    return n;
  };
  const QImage down = picture();
  const QRect box   = inked(down);
  CHECK(!box.isNull() && box.width() <= 16 && box.height() <= 16);
  // 20 pixels from the right edge, in the button's middle
  CHECK(std::abs(box.center().x() - 100) <= 2 && std::abs(box.center().y() - 20) <= 3);
  CHECK(colorful(down, true) > 3 && colorful(down, false) == 0);

  // the menu opens: it turns over; closes: back
  emit menu.aboutToShow();
  QTest::qWait(450);
  const QImage up = picture();
  CHECK(up != down);
  // a chevron pointing down is heavier above its middle, turned over below it
  CHECK((lean(down) < 0) != (lean(up) < 0));
  emit menu.aboutToHide();
  QTest::qWait(450);
  CHECK(picture() == down);

  button.setEnabled(false);
  const QImage off = picture();
  CHECK(colorful(off, false) > 3 && colorful(off, true) == 0);

  // a toolbar's button: the menu is its action's
  QToolButton tool(&window);
  QAction action("tool", nullptr);
  tool.setDefaultAction(&action);
  FluentMotion::animateMenuChevron(&tool);
  CHECK(!tool.property("fluentChevron").toBool());
  QMenu other;
  action.setMenu(&other);
  FluentMotion::animateMenuChevron(&tool);
  CHECK(tool.property("fluentChevron").toBool());
  CHECK(tool.findChildren<QWidget*>("fluentMenuChevron").size() == 1);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  qputenv("MO2R_ANIMATION_STATS", "1");
  qputenv("MO2R_ANIMATION_BENCH", "1");
  kit::captureLog("fluentmotion_test");
  withoutApplication();
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  app.setStyle("Fusion");
  // the offscreen platform has a screen of its own to change
  if (QGuiApplication::platformName() != "offscreen") {
    CHECK(false);
    return kit::finish("fluentmotion_test");
  }
  // and no fonts of its own: Windows' icon font, for the chevron
  const QString fonts = qEnvironmentVariable("WINDIR") + "/Fonts/";
  for (const char* file : {"SegoeIcons.ttf", "segmdl2.ttf"}) {
    QFontDatabase::addApplicationFont(fonts + file);
  }
  CHECK(FluentIcons::hasGlyphFont());

  const std::pair<const char*, void (*)()> parts[] = {
      {"levels", levels},       {"pacing", pacing},     {"screens", screens},
      {"popups", popups},       {"crossFades", crossFades},
      {"covering", covering},   {"backdrops", backdrops},
      {"pages", pages},         {"chevrons", chevrons}};
  for (const auto& [name, part] : parts) {
    std::printf("-- %s\n", name);
    part();
  }
  return kit::finish("fluentmotion_test");
}
