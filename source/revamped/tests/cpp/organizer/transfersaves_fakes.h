// MO2 Revamped: the profile as transfersavesdialog.cpp sees it, for transfersaves_test (not
// shipped). Force-included by coverage.ps1; the include guard keeps profile.h out.
#pragma once

#define PROFILE_H

#include <QDir>
#include <QString>

class Profile
{
public:
  QString m_name;
  QString m_savePath;

  QString name() const { return m_name; }
  QString savePath() const { return m_savePath; }
};
