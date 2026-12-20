// MO2 Revamped: a stand-in for settingstabs_test: a game whose plugin answers about a
// real deployment (deploymentapi.h), as Baldur's Gate 3's does
#pragma once

#include "test_fakes.h"

#include <QString>
#include <QStringList>
#include <QVariant>

class DeployingGame : public uitest::FakeGame
{
  Q_OBJECT
public:
  QVariant answer = QVariantMap{{"executables", QStringList{"bin/bg3.exe"}}};
  mutable QStringList asked;
  DeployingGame() : FakeGame("Deploying Game") {}

  Q_INVOKABLE QVariant deploymentTargets(const QString& profilePath) const
  {
    asked << profilePath;
    return answer;
  }
};
