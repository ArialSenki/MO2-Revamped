// MO2 Revamped: the settings and the window as the Text Files and INI Files tabs of the mod
// information window (modinfodialogtextfiles.cpp) see them, for textfilestab_test (not shipped).
// Force-included by coverage.ps1; the include guards keep the program's headers out.
#pragma once

#define SETTINGS_H
#define MODINFODIALOG_H

#include <utility.h>

#include <QSplitter>
#include <QStringList>

#include <algorithm>
#include <deque>

class GeometrySettings
{
public:
  QStringList saved;
  QStringList restored;
  void saveState(const QSplitter*) { saved << "splitter"; }
  bool restoreState(QSplitter*) const
  {
    const_cast<GeometrySettings*>(this)->restored << "splitter";
    return false;
  }
};

class Settings
{
public:
  mutable GeometrySettings m_geometry;
  GeometrySettings& geometry() const { return m_geometry; }
};
