// MO2 Revamped: for fluentmotion_test (not shipped): a widget of a class name that a page's
// entrance leaves alone (a web view draws on the graphics card).
#pragma once

#include <QWidget>

class QWebView : public QWidget
{
  Q_OBJECT

public:
  using QWidget::QWidget;
};
