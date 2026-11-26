// MO2 Revamped: answers the modal message boxes the organizer sources open (not shipped).
// A timer that runs inside the box's own event loop presses the next queued button, or
// the default one, and counts what it saw. Needs a QApplication; the tests run on the
// private desktop, so nothing reaches the user's screen.
#pragma once

#include <QAbstractButton>
#include <QApplication>
#include <QMessageBox>
#include <QObject>
#include <QPushButton>
#include <QString>
#include <QTimer>

#include <deque>
#include <vector>

namespace kit
{
class DialogCloser : public QObject
{
public:
  // the buttons to press, in order; once empty, the default (or the first) button
  std::deque<QMessageBox::StandardButton> answers;
  // the text of every box that was shown
  std::vector<QString> texts;
  std::vector<QString> titles;
  int closed = 0;
  // false: the boxes are left open (a test that closes one itself)
  bool enabled = true;

  DialogCloser()
  {
    m_timer.setInterval(15);
    QObject::connect(&m_timer, &QTimer::timeout, this, [this] {
      QWidget* w = QApplication::activeModalWidget();
      if (!w || !enabled) {
        return;
      }
      ++closed;
      auto* box = qobject_cast<QMessageBox*>(w);
      if (!box) {
        w->close();
        return;
      }
      texts.push_back(box->text());
      titles.push_back(box->windowTitle());
      QAbstractButton* target = nullptr;
      if (!answers.empty()) {
        target = box->button(answers.front());
        answers.pop_front();
      }
      if (!target) {
        target = box->defaultButton();
      }
      if (!target && !box->buttons().isEmpty()) {
        target = box->buttons().first();
      }
      if (target) {
        target->click();
      } else {
        box->close();
      }
    });
    m_timer.start();
  }

  ~DialogCloser() { m_timer.stop(); }

private:
  QTimer m_timer;
};
}  // namespace kit
