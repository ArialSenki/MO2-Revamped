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

// a plugin whose method of that name takes something else: it can't be asked
class OddListingGame : public QObject
{
  Q_OBJECT
public:
  Q_INVOKABLE QVariant archiveContents(int) const { return QVariant(1); }
};

class SilentGame : public QObject
{
  Q_OBJECT
};
