// MO2 Revamped: drives modal Qt dialogs in the uibase GUI tests (not shipped).
// whenShown() polls (from the dialog's own event loop) for a visible top-level widget, runs
// a function on it (look at it, click its buttons) and rejects it if the function left it
// open; if none shows up in time the test fails and whatever modal widget is open is closed,
// so a broken test never hangs.
#pragma once

#include "test_common.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDialog>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <memory>

namespace uitest
{
struct Pending
{
  bool fired    = false;
  bool timedOut = false;
};

inline QWidget* findShown(const std::function<bool(QWidget*)>& pred)
{
  for (QWidget* w : QApplication::topLevelWidgets()) {
    if (w->isVisible() && pred(w)) {
      return w;
    }
  }
  return nullptr;
}

inline QWidget* shownByName(const QString& name)
{
  return findShown([&](QWidget* w) {
    return w->objectName() == name;
  });
}

inline std::shared_ptr<Pending> whenShown(const std::function<bool(QWidget*)>& pred,
                                          const std::function<void(QWidget*)>& fn,
                                          int timeoutMs = 8000)
{
  auto state   = std::make_shared<Pending>();
  auto* timer  = new QTimer(qApp);
  auto elapsed = std::make_shared<int>(0);
  timer->setInterval(20);
  QObject::connect(timer, &QTimer::timeout, qApp, [=] {
    QWidget* w = findShown(pred);
    if (w == nullptr) {
      *elapsed += 20;
      if (*elapsed >= timeoutMs) {
        timer->stop();
        timer->deleteLater();
        state->timedOut = true;
        std::printf("FAIL: no dialog showed up in time\n");
        ++failures;
        if (QWidget* m = QApplication::activeModalWidget()) {
          m->close();
        }
      }
      return;
    }
    timer->stop();
    timer->deleteLater();
    state->fired = true;
    QPointer<QWidget> guard(w);
    fn(w);
    if (guard != nullptr && guard->isVisible()) {
      if (auto* d = qobject_cast<QDialog*>(guard.data())) {
        d->reject();
      } else {
        guard->close();
      }
    }
  });
  timer->start();
  return state;
}

inline std::shared_ptr<Pending> whenNamed(const QString& name,
                                          const std::function<void(QWidget*)>& fn,
                                          int timeoutMs = 8000)
{
  return whenShown(
      [name](QWidget* w) {
        return w->objectName() == name;
      },
      fn, timeoutMs);
}

// the button of a dialog with that text (or null)
template <class T = QAbstractButton>
inline T* buttonText(QWidget* dialog, const QString& text)
{
  for (T* b : dialog->findChildren<T*>()) {
    if (b->text() == text) {
      return b;
    }
  }
  return nullptr;
}

// a key press and release, sent straight to the widget (QtTest isn't linked in)
inline void keyClick(QWidget* w, int key, Qt::KeyboardModifiers mods = Qt::NoModifier,
                     const QString& text = QString())
{
  QKeyEvent press(QEvent::KeyPress, key, mods, text);
  QCoreApplication::sendEvent(w, &press);
  QKeyEvent release(QEvent::KeyRelease, key, mods, text);
  QCoreApplication::sendEvent(w, &release);
}

// a mouse click on the widget at a point
inline void mouseClick(QWidget* w, const QPoint& pos, Qt::MouseButton button = Qt::LeftButton,
                       Qt::KeyboardModifiers mods = Qt::NoModifier)
{
  const QPointF global = w->mapToGlobal(QPointF(pos));
  QMouseEvent press(QEvent::MouseButtonPress, QPointF(pos), global, button, button, mods);
  QCoreApplication::sendEvent(w, &press);
  QMouseEvent release(QEvent::MouseButtonRelease, QPointF(pos), global, button, Qt::NoButton, mods);
  QCoreApplication::sendEvent(w, &release);
}}  // namespace uitest
