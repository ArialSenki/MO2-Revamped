// MO2 Revamped: the Wabbajack instance code's host (wabbajackinstancehost.h) for the running
// program: each call goes to the settings, the current profile, the shell or the desktop
// services that wabbajackinstance.cpp used to call itself.
#pragma once

#include "wabbajackinstancehost.h"

class OrganizerCore;

class OrganizerWabbajackInstanceHost : public IWabbajackInstanceHost
{
public:
  explicit OrganizerWabbajackInstanceHost(OrganizerCore& core);

  QString settingsFile() const override;
  QString baseFolder() const override;
  QString modsFolder() const override;
  const MOBase::IPluginGame* managedGame() const override;
  std::vector<std::tuple<QString, QString, int>> activeMods() const override;

  void openUrl(const QUrl& url) override;
  void explore(const QString& folder) override;
  bool startProgram(const QString& program, const QString& folder) override;

private:
  OrganizerCore& m_core;
};
