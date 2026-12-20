// MO2 Revamped: stand-ins of game plugins for deploymentapi_test: one that
// declares a deployment through its invokable method, one written before it
#pragma once

#include <QObject>
#include <QString>
#include <QVariant>

class DeclaringGame : public QObject
{
  Q_OBJECT
public:
  QVariant answer;
  mutable QString asked;

  Q_INVOKABLE QVariant deploymentTargets(const QString& profilePath) const
  {
    asked = profilePath;
    return answer;
  }
};

class PlainGame : public QObject
{
  Q_OBJECT
};
