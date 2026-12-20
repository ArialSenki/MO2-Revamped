// MO2 Revamped: the bases of organizercore_test's game, with the methods a game plugin
// may have for MO2 to ask through Qt: a real deployment, its archives' files
#pragma once

#include "test_fakes.h"

#include <QVariant>

#include <functional>

class OcDeployingGame : public uitest::FakeGame
{
  Q_OBJECT
public:
  OcDeployingGame() : FakeGame("Skyrim Special Edition") {}

  // nothing: the game has no real deployment
  std::function<QVariant(const QString&)> deployment;

  Q_INVOKABLE QVariant deploymentTargets(const QString& profilePath) const
  {
    return deployment ? deployment(profilePath) : QVariant();
  }
};

class OcListingGame : public OcDeployingGame
{
  Q_OBJECT
public:
  mutable int asked = 0;

  Q_INVOKABLE QVariant archiveContents(const QVariant&) const
  {
    ++asked;
    return {};
  }
};
