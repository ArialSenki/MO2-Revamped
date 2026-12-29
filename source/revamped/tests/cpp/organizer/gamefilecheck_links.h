#pragma once
// what the test's own handler of steam:// links was asked to open

#include <QObject>
#include <QStringList>
#include <QUrl>

class Links : public QObject
{
  Q_OBJECT

public:
  QStringList opened;

public slots:
  void open(const QUrl& url) { opened << url.toString(); }
};
