// MO2 Revamped: the instance's settings as screenfitter.cpp sees them, force-included into
// windowfit_test (not shipped)
#pragma once

#define SETTINGS_H

#include <QString>

class Settings
{
public:
  // the instance's settings, or null when none is loaded
  static inline Settings* current = nullptr;
  static Settings* maybeInstance() { return current; }

  QString file;
  QString filename() const { return file; }
};
