// MO2 Revamped: the settings and the window as the Categories, Notes and Optional Plugins tabs
// of the mod information window see them, for modinfotabs_test (not shipped). Force-included by
// coverage.ps1; the include guards keep the program's headers out.
#pragma once

#define SETTINGS_H
#define MODINFODIALOG_H

#include <utility.h>

#include <QColor>
#include <QInputDialog>
#include <QSplitter>
#include <QStringList>

class GeometrySettings
{
public:
  QStringList saved;
  QStringList restored;
  void saveState(const QSplitter* s) { saved << s->objectName(); }
  bool restoreState(QSplitter* s) const
  {
    const_cast<GeometrySettings*>(this)->restored << s->objectName();
    return false;
  }
};

class Settings
{
public:
  mutable GeometrySettings m_geometry;
  GeometrySettings& geometry() const { return m_geometry; }
};

class ColorSettings
{
public:
  // black on light colors, white on dark ones
  static QColor idealTextColor(const QColor& background)
  {
    return background.lightness() > 127 ? QColor(Qt::black) : QColor(Qt::white);
  }
};
