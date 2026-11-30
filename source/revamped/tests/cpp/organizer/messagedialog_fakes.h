// MO2 Revamped: what the notices (messagedialog.cpp) see of the program, for
// messagedialog_test (not shipped): the "sound only" setting and a window with the class name
// of the collection's. Force-included by coverage.ps1; the include guard keeps the real
// settings out.
#pragma once

#define SETTINGS_H

#include <QDialog>

class GlobalSettings
{
public:
  static inline bool s_soundOnly = false;
  static bool noticeSoundOnly() { return s_soundOnly; }
};

class CollectionDialog : public QDialog
{
  Q_OBJECT
public:
  using QDialog::QDialog;
};
