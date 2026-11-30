// MO2 Revamped: the global settings as fluentdialogs.cpp asks them (which windows have
// grown once), kept in memory, for fluentdialogs_test (not shipped). Force-included by
// coverage.ps1; the include guard keeps settings.h out.
#pragma once

#define SETTINGS_H

#include <QMap>
#include <QString>
#include <QVariant>

class GlobalSettings
{
public:
  static QMap<QString, QVariant>& values()
  {
    static QMap<QString, QVariant> v;
    return v;
  }
  static QVariant value(const QString& key, const QVariant& def = {})
  {
    return values().value(key, def);
  }
  static void setValue(const QString& key, const QVariant& v) { values()[key] = v; }
};
