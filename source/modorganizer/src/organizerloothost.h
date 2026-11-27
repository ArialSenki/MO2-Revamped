// MO2 Revamped: Loot's host (loothost.h) for the running program: each call goes
// to OrganizerCore, or to spawn.cpp for starting lootcli.
#pragma once

#include "loothost.h"

class OrganizerCore;

class OrganizerLootHost : public ILootHost
{
public:
  explicit OrganizerLootHost(OrganizerCore& core);

  QString profilePath() const override;
  QString reportPath() const override;
  void prepareVFS() override;
  std::vector<QString> enabledPlugins() const override;
  lootcli::LogLevels lootLogLevel() const override;
  QString language() const override;
  QString lootGameName() const override;
  QString gameDirectory() const override;
  HANDLE startLootcli(QWidget* parent, const spawn::SpawnParameters& sp) override;

private:
  OrganizerCore& m_core;
};
