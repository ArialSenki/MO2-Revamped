// MO2 Revamped: answers the modal message boxes the organizer sources open (not shipped).
// A timer that runs inside the box's own event loop presses the next queued button, or
// the default one, and counts what it saw. Needs a QApplication; the tests run on the
// private desktop, so nothing reaches the user's screen.
#pragma once

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QLabel>
#include <QMessageBox>
#include <QObject>
#include <QPushButton>
#include <QString>
#include <QStringList>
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

// presses buttons by their text in any modal dialog (the task dialogs and Fluent prompts, which
// are not message boxes): the next text of `answers` is the button whose text contains it
// (case aside); with no answer left, or no such button, the dialog is closed. Keeps the
// titles of the dialogs it saw and the texts of their buttons.
class ButtonClicker : public QObject
{
public:
  std::deque<QString> answers;
  std::vector<QString> titles;
  std::vector<QStringList> buttonTexts;
  // the text of every label in the dialogs seen, joined
  std::vector<QString> labelTexts;
  // a check box whose text contains this is checked before the button is pressed
  QString tick;
  int closed = 0;

  ButtonClicker()
  {
    m_timer.setInterval(15);
    QObject::connect(&m_timer, &QTimer::timeout, this, [this] {
      QWidget* w = QApplication::activeModalWidget();
      if (!w) {
        return;
      }
      ++closed;
      titles.push_back(w->windowTitle());
      QString labels;
      for (auto* l : w->findChildren<QLabel*>()) {
        labels += l->text() + "\n";
      }
      labelTexts.push_back(labels);
      if (!tick.isEmpty()) {
        for (auto* c : w->findChildren<QCheckBox*>()) {
          if (c->text().contains(tick, Qt::CaseInsensitive)) {
            c->setChecked(true);
          }
        }
      }
      QStringList texts;
      QAbstractButton* target = nullptr;
      const QString wanted    = answers.empty() ? QString() : answers.front();
      for (auto* b : w->findChildren<QAbstractButton*>()) {
        texts << b->text();
        if (!target && !wanted.isEmpty() && b->text().contains(wanted, Qt::CaseInsensitive)) {
          target = b;
        }
      }
      buttonTexts.push_back(texts);
      if (!answers.empty()) {
        answers.pop_front();
      }
      if (target) {
        target->click();
      } else {
        w->close();
      }
    });
    m_timer.start();
  }

  ~ButtonClicker() { m_timer.stop(); }

  bool sawButton(const QString& text) const
  {
    for (const auto& list : buttonTexts) {
      for (const auto& t : list) {
        if (t.contains(text, Qt::CaseInsensitive)) {
          return true;
        }
      }
    }
    return false;
  }

private:
  QTimer m_timer;
};
}  // namespace kit
