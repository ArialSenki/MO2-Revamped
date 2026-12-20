// MO2 Revamped: the mod and the settings as overwriteinfodialog.cpp sees them, for
// overwriteinfo_test (not shipped). Force-included by coverage.ps1; the include guards keep the
// program's headers out.
#pragma once

#define MODINFO_H
#define ORGANIZERCORE_H
#define SETTINGS_H

#include <QSharedPointer>
#include <QString>
#include <QStringList>

class QWidget;
class QHeaderView;

class ModInfo
{
public:
  using Ptr = QSharedPointer<ModInfo>;
  QString m_path;
  QString absolutePath() const { return m_path; }
};

class GeometrySettings
{
public:
  mutable QStringList calls;
  bool hasState = false;
  bool restoreGeometry(QWidget*) const
  {
    calls << "restoreGeometry";
    return true;
  }
  bool restoreState(QHeaderView*) const
  {
    calls << "restoreState";
    return hasState;
  }
  void saveGeometry(const QWidget*) { calls << "saveGeometry"; }
  void saveState(const QHeaderView*) { calls << "saveState"; }
};

class Settings
{
public:
  mutable GeometrySettings m_geometry;
  GeometrySettings& geometry() const { return m_geometry; }
  static Settings& instance()
  {
    static Settings settings;
    return settings;
  }
};
