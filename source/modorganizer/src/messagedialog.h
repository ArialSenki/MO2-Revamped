/*
Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This file is part of Mod Organizer.

Mod Organizer is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Mod Organizer is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Mod Organizer.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifndef MESSAGEDIALOG_H
#define MESSAGEDIALOG_H

#include <QColor>
#include <QPointer>
#include <QWidget>

class QTimer;

/**
 * a Windows 11 style notice: a small card with an info glyph and the text
 * that rises in over the bottom of a window, never takes the focus, and fades
 * away by itself after a moment (it waits while the mouse is over it; a click
 * dismisses it). The theme sets its colors (qproperty-cardColor and so on);
 * without them it follows the palette.
 **/
class MessageDialog : public QWidget
{
  Q_OBJECT
  Q_PROPERTY(QColor cardColor MEMBER m_card)
  Q_PROPERTY(QColor lineColor MEMBER m_line)
  Q_PROPERTY(QColor textColor MEMBER m_ink)

public:
  /**
   * @brief constructor
   *
   * @param text the message to display
   * @param reference widget the message is shown over, at its bottom center;
   *        nullptr shows it at the bottom of the screen
   **/
  explicit MessageDialog(const QString& text, QWidget* reference);

  ~MessageDialog() override;

  /**
   * factory function for message dialogs. This can be used as a fire-and-forget. The
   *message will automatically positioned to the reference dialog and get a reasonable
   *view time
   *
   * @param text the text to display. The length of this text is used to determine how
   *long the dialog is to be shown
   * @param reference the reference widget on top of which the message should be
   *displayed; the main window when nullptr, the screen when there is none
   * @param true if the message should bring MO to front to ensure this message is
   *visible. MO2 Revamped: off by default; on, the notice is one the user must see,
   *shown even while a collection installs or notices are set to sound only
   *(Settings' "applies when it starts again", errors and warnings)
   **/
  static void showMessage(const QString& text, QWidget* reference,
                          bool bringToFront = false);

  // MO2 Revamped: a notice about a whole task (a collection that starts,
  // pauses or ends): shown even in the collection's quiet mode, the one
  // notice the user gets for it
  static void showStatus(const QString& text);

  // shows the notices that waited for a dialog to close, once none is open
  static void showWaitingNotices();

  QSize sizeHint() const override;

protected:
  void paintEvent(QPaintEvent* event) override;
  void enterEvent(QEnterEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;
  // MO2 Revamped: clicks outside the card (its shadow) go to what is under it
  bool nativeEvent(const QByteArray& eventType, void* message,
                   qintptr* result) override;

private:
  QString m_text;
  // the text as asked for, and how many times it was asked for while shown
  QString m_base;
  int m_count = 1;
  QPointer<QWidget> m_reference;
  QTimer* m_timer;
  QColor m_card, m_line, m_ink;
  bool m_closing = false;
  // the mouse is over it
  bool m_hovered = false;

  // the text's height when wrapped to width
  int textHeight(int width) const;
  QRect cardRect() const;
  void place();
  void dismiss();
  // the notices still shown over parent, placed again from the bottom
  static void restack(QWidget* parent);
  static void showNotice(const QString& text, QWidget* reference, bool bringToFront,
                   bool status);
};

#endif  // MESSAGEDIALOG_H
