// MO2 Revamped: what a profile asks of the windows and the shell (profile.cpp used to open them
// itself): sending files to the Recycle Bin, and the notice that a profile's game settings were
// restored. profilehost.cpp has the real one; the tests of profile.cpp stand in with a fake,
// so the profile compiles and runs without the Fluent dialogs or the Recycle Bin.
#pragma once

#include <QString>
#include <QStringList>

#include "shared/util.h"

class IProfileHost
{
public:
  virtual ~IProfileHost() = default;

  // sends the files or folders to the Recycle Bin (Windows asks first where there is none)
  // and says what is still there
  virtual MOShared::ShellRemoveResult removeToRecycleBin(const QStringList& paths) = 0;

  // "these game settings files were missing and were copied again"; called on the main
  // thread, may show a dialog and return when it is closed
  virtual void showIniRestoredNotice(const QString& title, const QString& text) = 0;
};

// the host profiles use
IProfileHost& profileHost();
