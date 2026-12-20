// MO2 Revamped: stand-ins of game plugins for gamearchives_test: one that lists
// the files of its archives through its invokable method, one without it
#pragma once

#include <QObject>
#include <QVariant>

class ListingGame : public QObject
{
  Q_OBJECT
public:
  QVariant answer;
  mutable QVariant asked;

  Q_INVOKABLE QVariant archiveContents(const QVariant& mods) const
  {
    asked = mods;
    return answer;
  }
};

class SilentGame : public QObject
{
  Q_OBJECT
};
